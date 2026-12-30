/* P5: actual product controller fragments with real support adapters.
 * XPLM is the mock boundary for datarefs and commands. Audio, aircraft-file
 * IO and GUI/diagnostic sinks are deliberately outside this dry test. */
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <XPLMDataAccess.h>
#include <XPLMPlugin.h>
#include <XPLMProcessing.h>
#include <XPLMUtilities.h>
#if IBM
#include <windows.h>
#include <bcrypt.h>
#elif !APL
#include <fcntl.h>
#include <unistd.h>
#endif

#if BP_SUPPORT_ORACLE
#include <acfutils/dr.h>
#include <acfutils/dr_cmd_reg.h>
#include <acfutils/helpers.h>
#include <acfutils/math.h>
#include <acfutils/perf.h>
#else
#include "support/dataref.h"
#include "support/dataref_registry.h"
#include "support/math_support.h"
#endif
#include "bp.h"
#include "cfg.h"
#include "msg.h"
#include "telemetry.h"
#include "trace.h"
#include "handling_timing.h"
#include "pushback_motion_force.h"
#include "towbar_speed.h"
#include "towbar_finish.h"

/* The fixture checks are independent of NDEBUG. Product ASSERT/VERIFY retain
 * the original compilation policy; no product fragments use C assert(). */
#undef assert
#define assert(expr) do { if (!(expr)) { \
    fprintf(stderr, "Fixture assertion failed: %s (%s:%d)\n", #expr, __FILE__, __LINE__); \
    abort(); \
} } while (0)

#ifndef UNUSED
#define UNUSED(x) ((void)(x))
#endif
#define _(x) (x)
#define BP_WARN_LOG "[W] "
#define BP_INFO_LOG "[I] "
#define BP_ERROR_LOG "[E] "
#define BP_FATAL_LOG "[F] "

#include "controller_declarations.inc"

bp_state_t bp;
bp_long_state_t bp_ls;
push_manual_t push_manual;
bool_t bp_started, bp_connected, slave_mode, pb_set_remote, pb_set_override;
bool_t op_complete, plan_complete, late_plan_requested;
int bp_xp_ver = 12200;
conf_t *bp_conf;
static bool_t cfg_ignore_park_break, fast, inited;
static const char *bp_hint_status_str;
static XPLMCommandRef disco_cmd, recon_cmd, clear_ack_cmd, tug_reload_cmd;
static dr_t sun_pitch_dr;
static alc_t *alc;
static bool_t cache_shell_enabled = B_TRUE, cache_ready_value = B_TRUE;
static int cycle;

/* SDK spy. Foreign references store only simulator-native values, not dr_t
 * stand-ins. Published refs dispatch through the actual registered callbacks. */
typedef struct {
    char name[128];
    XPLMDataTypeID type;
    int active, writable, registered, n;
    int i, ai[17];
    float f, af[17];
    double d;
    unsigned char bytes[128];
    void *read, *write;
    XPLMGetDatai_f ri; XPLMSetDatai_f wi;
    XPLMGetDataf_f rf; XPLMSetDataf_f wf;
    XPLMGetDatad_f rd; XPLMSetDatad_f wd;
    XPLMGetDatavi_f rai; XPLMSetDatavi_f wai;
    XPLMGetDatavf_f raf; XPLMSetDatavf_f waf;
    XPLMGetDatab_f rb; XPLMSetDatab_f wb;
} sdk_ref_t;
static sdk_ref_t refs[256];
static unsigned allocated, live_owners, brake_writes, zero_brake_writes;
static unsigned steer_writes, leg_writes, force_writes, quaternion_writes;
static float pedal_left, pedal_right;
static const char *left_name = "sim/cockpit2/controls/left_brake_ratio";
static const char *right_name = "sim/cockpit2/controls/right_brake_ratio";
static const char *park_name = "sim/flightmodel/controls/parkbrake";
static const char *park_ratio_name = "sim/cockpit2/controls/wheel_brake_ratio";
static const char *park_valve_name = "sim/cockpit2/controls/park_brake_valve";
static const char *park_trap_name = "sim/aircraft/gear/acf_park_brake_trap";

static sdk_ref_t *find(const char *name)
{
    for (unsigned j = 0; j < allocated; j++)
        if (refs[j].active && !strcmp(refs[j].name, name)) return &refs[j];
    return NULL;
}
static sdk_ref_t *add(const char *name, XPLMDataTypeID type, int writable, int n)
{
    assert(!find(name) && allocated < ARRAY_NUM_ELEM(refs));
    sdk_ref_t *r = &refs[allocated++];
    assert(strlen(name) < sizeof(r->name));
    strcpy(r->name, name);
    r->type = type; r->writable = writable; r->active = 1; r->n = n;
    return r;
}
static sdk_ref_t *checked(XPLMDataRef ref)
{
    sdk_ref_t *r = ref;
    assert(r && r->active);
    return r;
}
static sdk_ref_t *required(const char *name)
{
    sdk_ref_t *r = find(name);
    assert(r);
    return r;
}
XPLMDataRef XPLMFindDataRef(const char *name)
{ printf("find %s\n", name); return find(name); }
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef ref)
{ sdk_ref_t *r = checked(ref); printf("type %s %d\n", r->name, r->type); return r->type; }
int XPLMCanWriteDataRef(XPLMDataRef ref)
{ sdk_ref_t *r = checked(ref); printf("writable %s %d\n", r->name, r->writable); return r->writable; }

static void record_write(sdk_ref_t *r, double v)
{
    assert(r->writable);
    if (!strcmp(r->name, left_name) || !strcmp(r->name, right_name)) {
        ++brake_writes;
        if (v == 0) {
            ++zero_brake_writes;
            /* Same held-pedal/parkbrake interaction as the existing controller fixture. */
            if (pedal_left > .1f && pedal_right > .1f) {
                required(park_name)->f = 0;
                required(park_ratio_name)->f = 0;
                required(park_valve_name)->i = 0;
                puts("plant synthetic park release");
            }
        }
    }
    if (strstr(r->name, "/forces/")) ++force_writes;
}
#define SCALAR(suffix, type, field, read_cb, write_cb, fmt, cast) \
type XPLMGetData##suffix(XPLMDataRef ref) { \
    sdk_ref_t *r = checked(ref); \
    type v = r->read_cb ? r->read_cb(r->read) : r->field; \
    printf("get" #suffix " %s " fmt "\n", r->name, (cast)v); return v; \
} \
void XPLMSetData##suffix(XPLMDataRef ref, type v) { \
    sdk_ref_t *r = checked(ref); record_write(r, v); \
    printf("set" #suffix " %s " fmt "\n", r->name, (cast)v); \
    if (r->write_cb) r->write_cb(r->write, v); else r->field = v; \
}
SCALAR(i, int, i, ri, wi, "%d", int)
SCALAR(f, float, f, rf, wf, "%a", double)
SCALAR(d, double, d, rd, wd, "%a", double)

static int array_count(sdk_ref_t *r, int off, int n)
{ assert(off >= 0 && n >= 0); return off >= r->n ? 0 : MIN(n, r->n - off); }
#define ARRAY(suffix, type, field, read_cb, write_cb, fmt, cast) \
int XPLMGetData##suffix(XPLMDataRef ref, type *out, int off, int n) { \
    sdk_ref_t *r = checked(ref); \
    printf("get" #suffix " %s %d %d %d\n", r->name, off, n, !!out); \
    if (r->read_cb) return r->read_cb(r->read, out, off, n); \
    if (!out) return r->n; n = array_count(r, off, n); \
    if (n) memcpy(out, r->field+off, n*sizeof(type)); return n; \
} \
void XPLMSetData##suffix(XPLMDataRef ref, type *in, int off, int n) { \
    sdk_ref_t *r = checked(ref); assert(r->writable); \
    printf("set" #suffix " %s %d %d", r->name, off, n); \
    for (int j=0; j<n; j++) printf(" " fmt, (cast)in[j]); putchar('\n'); \
    if (strstr(r->name, "/tire_steer_cmd")) ++steer_writes; \
    if (strstr(r->name, "/acf_gear_leglen")) ++leg_writes; \
    if (!strcmp(r->name, "sim/flightmodel/position/q")) ++quaternion_writes; \
    if (r->write_cb) r->write_cb(r->write, in, off, n); \
    else { n = array_count(r, off, n); if (n) memcpy(r->field+off,in,n*sizeof(type)); } \
}
ARRAY(vi, int, ai, rai, wai, "%d", int)
ARRAY(vf, float, af, raf, waf, "%a", double)
int XPLMGetDatab(XPLMDataRef ref, void *out, int off, int n)
{
    sdk_ref_t *r = checked(ref);
    printf("getb %s %d %d %d\n", r->name, off, n, !!out);
    if (r->rb) return r->rb(r->read, out, off, n);
    if (!out) return r->n;
    n = array_count(r, off, n); if (n) memcpy(out, r->bytes+off, n); return n;
}
void XPLMSetDatab(XPLMDataRef ref, void *in, int off, int n)
{
    sdk_ref_t *r = checked(ref); assert(r->writable);
    printf("setb %s %d %d\n", r->name, off, n);
    if (r->wb) r->wb(r->write, in, off, n);
    else { n = array_count(r, off, n); if (n) memcpy(r->bytes+off, in, n); }
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type,
    int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi,
    XPLMGetDataf_f rf, XPLMSetDataf_f wf, XPLMGetDatad_f rd, XPLMSetDatad_f wd,
    XPLMGetDatavi_f rai, XPLMSetDatavi_f wai, XPLMGetDatavf_f raf,
    XPLMSetDatavf_f waf, XPLMGetDatab_f rb, XPLMSetDatab_f wb,
    void *read, void *write)
{
    sdk_ref_t *r = add(name, type, writable, 0);
    ++live_owners; r->registered = 1;
    r->ri=ri; r->wi=wi; r->rf=rf; r->wf=wf; r->rd=rd; r->wd=wd;
    r->rai=rai; r->wai=wai; r->raf=raf; r->waf=waf; r->rb=rb; r->wb=wb;
    r->read=read; r->write=write;
    printf("register %s %d %d %d%d%d%d%d%d%d%d%d%d%d%d\n", name, type,
        writable, !!ri, !!wi, !!rf, !!wf, !!rd, !!wd, !!rai, !!wai,
        !!raf, !!waf, !!rb, !!wb);
    return r;
}
void XPLMUnregisterDataAccessor(XPLMDataRef ref)
{
    sdk_ref_t *r = checked(ref); assert(r->registered && live_owners);
    r->active = 0; --live_owners; printf("unregister %s\n", r->name);
}
XPLMPluginID XPLMFindPluginBySignature(const char *name)
{
    printf("lookup %s\n", name);
    return !strcmp(name, "xplanesdk.examples.DataRefEditor") ? 31 : 32;
}
void XPLMSendMessageToPlugin(XPLMPluginID id, int message, void *arg)
{
    const char *name = arg;
    sdk_ref_t *r = required(name);
    assert(r->registered && message == 0x01000000 && (id == 31 || id == 32));
    /* A reader can already query the published dataref inside notification. */
    if (r->type == xplmType_IntArray) assert(r->rai(r->read, NULL, 0, 0) == 17);
    else assert(r->rf && isfinite(r->rf(r->read)));
    printf("notify %d %x %s\n", id, message, name);
}

typedef struct {
    char name[80]; XPLMCommandCallback_f handler; int before; void *ref;
} sdk_cmd_t;
static sdk_cmd_t commands[8];
static unsigned ncommands, live_commands;
XPLMCommandRef XPLMFindCommand(const char *name)
{
    printf("command-find %s\n", name);
    for (unsigned j=0; j<ncommands; j++) if (!strcmp(commands[j].name,name)) return &commands[j];
    return NULL;
}
XPLMCommandRef XPLMCreateCommand(const char *name, const char *desc)
{
    UNUSED(desc);
    printf("command %s\n", name);
    for (unsigned j=0; j<ncommands; j++) if (!strcmp(commands[j].name,name)) return &commands[j];
    assert(ncommands < ARRAY_NUM_ELEM(commands));
    sdk_cmd_t *c = &commands[ncommands++]; strcpy(c->name,name); return c;
}
void XPLMRegisterCommandHandler(XPLMCommandRef cmd, XPLMCommandCallback_f f,
    int before, void *ref)
{
    sdk_cmd_t *c = cmd; assert(c && !c->handler);
    c->handler=f; c->before=before; c->ref=ref; ++live_commands;
    printf("command-register %s %d\n", c->name, before);
}
void XPLMUnregisterCommandHandler(XPLMCommandRef cmd, XPLMCommandCallback_f f,
    int before, void *ref)
{
    sdk_cmd_t *c = cmd; assert(c && c->handler == f && c->before == before && c->ref == ref);
    c->handler=NULL; --live_commands; printf("command-unregister %s %d\n", c->name, before);
}
int XPLMGetCycleNumber(void) { return cycle; }
void XPLMSpeakString(const char *msg) { printf("speak %s\n", msg); }

/* Explicit peripheral boundaries. No adapter under test is stubbed. */
static void fixture_log(const char *s) { fputs(s, stderr); fflush(stderr); }
bool_t bp_fast_ground_handling(void) { return fast; }
static bool_t read_acf_file_info(void) { return B_TRUE; }
void msg_play(message_t msg) { printf("voice %d\n", msg); }
double msg_dur(message_t msg) { UNUSED(msg); return 4; }
bool emergency_tow_is_active(void) { return false; }
void bp_emergency_tow_session_end_notify(bool_t done) { assert(!done); }
void bp_cam_cancel(void) { puts("planner cancel"); }
void manual_bp_stop(void) { memset(&push_manual, 0, sizeof(push_manual)); }
void bp_conf_set_save_enabled(bool_t enabled) { printf("settings %d\n", enabled); }
void bp_done_notify(void) { puts("done-notify"); }
void bp_reconnect_notify(void) { puts("reconnect-notify"); }
static void disco_intf_hide(void) { puts("hide-disconnect"); }
static void telemetry_stop(void) {}
static void trace_record_frame(void) {}
void bp_trace_end(void) {}
int bp_trace_enabled(void) { return 0; }
bp_trace_observation_t *bp_trace_observation(void) { abort(); }
void bp_trace_gear_contact(bp_trace_gear_source_t source, int count, const int *contact)
{ UNUSED(source); UNUSED(count); UNUSED(contact); }
void bp_trace_force_clear(void) { puts("trace force-clear"); }
void bp_trace_orientation(double delta, const double q[4])
{ UNUSED(q); printf("trace orientation %a\n", delta); }
void bp_trace_force(double axial, double yaw) { printf("trace force %a %a\n", axial, yaw); }
void bp_trace_steering(double target, double dt) { printf("trace steer %a %a\n", target,dt); }
void wing_walker_free(wing_walker_t *walker) { UNUSED(walker); assert(0); }
void tug_free(tug_t *tug)
{
    assert(list_is_empty(&tug->segs)); list_destroy(&tug->segs);
    free(tug->info); free(tug); puts("tug-free");
}
static int audio_owner;
alc_t *openal_init(const char *device, bool_t shared)
{
    printf("audio open %s %d\n", device ? device : "default", shared);
    assert(!audio_owner); audio_owner=1; return (alc_t *)&audio_owner;
}
void openal_fini(alc_t *ctx) { assert(ctx == (alc_t *)&audio_owner && audio_owner); audio_owner=0; }
void wav_set_pitch(wav_t *wav, float pitch) { UNUSED(wav); printf("audio pitch %a\n", (double)pitch); }
bool_t wav_play(wav_t *wav) { UNUSED(wav); assert(0); return B_FALSE; }
void wav_stop(wav_t *wav) { UNUSED(wav); assert(0); }
static int disco_handler(XPLMCommandRef c, XPLMCommandPhase p, void *r)
{ UNUSED(c); UNUSED(p); UNUSED(r); assert(0); return 0; }
static int clear_ack_handler(XPLMCommandRef c, XPLMCommandPhase p, void *r)
{ UNUSED(c); UNUSED(p); UNUSED(r); assert(0); return 0; }
static int reload_tug_handler(XPLMCommandRef c, XPLMCommandPhase p, void *r)
{ UNUSED(c); UNUSED(p); UNUSED(r); assert(0); return 0; }

#include "controller_functions.inc"

static void simulator_refs(void)
{
    const char *floats[] = {left_name,right_name,park_name,park_ratio_name,
        "sim/cockpit2/controls/parking_brake_ratio", "sim/flightmodel/forces/M_plug_acf",
        "sim/flightmodel/forces/N_plug_acf", "sim/flightmodel/weight/m_total",
        "sim/flightmodel/position/phi", "sim/flightmodel/position/theta",
        "sim/flightmodel/position/psi", "sim/flightmodel/position/local_vx",
        "sim/flightmodel/position/local_vy", "sim/flightmodel/position/local_vz",
        "sim/time/total_running_time_sec", "sim/aircraft/weight/acf_m_max",
        "sim/aircraft/gear/acf_nw_steerdeg1", "sim/aircraft/gear/acf_nw_steerdeg2",
        "sim/graphics/scenery/sun_pitch_degrees"};
    for (size_t j=0; j<ARRAY_NUM_ELEM(floats); j++) add(floats[j],xplmType_Float,1,1);
    /* Mixed native widths, specifically including a double force accumulator. */
    const char *doubles[] = {"sim/flightmodel/forces/faxil_plug_acf",
        "sim/flightmodel/position/local_x", "sim/flightmodel/position/local_y",
        "sim/flightmodel/position/local_z", "sim/flightmodel/position/latitude",
        "sim/flightmodel/position/longitude"};
    for (size_t j=0; j<ARRAY_NUM_ELEM(doubles); j++) add(doubles[j],xplmType_Double,1,1);
    const char *ints[] = {"sim/operation/override/override_wheel_steer",
        "sim/cockpit2/controls/nosewheel_steer_on", "sim/flightmodel/failures/onground_any",
        "sim/aircraft/engine/acf_num_engines", "sim/weather/region/runway_friction",
        "sim/weather/runway_friction", "sim/cockpit/electrical/landing_lights_on",
        "sim/cockpit/electrical/taxi_light_on", "sim/time/paused",
        "sim/cockpit2/switches/beacon_on", park_valve_name, park_trap_name};
    for (size_t j=0; j<ARRAY_NUM_ELEM(ints); j++) add(ints[j],xplmType_Int,1,1);
    const char *fa[] = {"sim/flightmodel/parts/tire_z_no_deflection",
        "sim/flightmodel/parts/tire_x_no_deflection", "sim/flightmodel2/gear/tire_rotation_speed_rad_sec",
        "sim/aircraft/parts/acf_gear_leglen", "sim/flightmodel2/gear/tire_radius_mtrs",
        "sim/aircraft/parts/acf_gear_tirrad", "sim/flightmodel/parts/tire_steer_cmd",
        "sim/joystick/joy_mapped_axis_value", "sim/aircraft/parts/acf_gear_deploy"};
    for (size_t j=0; j<ARRAY_NUM_ELEM(fa); j++) add(fa[j],xplmType_FloatArray,1,10);
    const char *ia[] = {"sim/operation/override/override_planepath",
        "sim/aircraft/parts/acf_gear_type", "sim/flightmodel2/gear/on_ground",
        "sim/aircraft/overflow/acf_gear_steers", "sim/flightmodel/engine/ENGN_running"};
    for (size_t j=0; j<ARRAY_NUM_ELEM(ia); j++) add(ia[j],xplmType_IntArray,1,10);
    add("sim/flightmodel/position/q",xplmType_FloatArray,1,4)->af[0]=1;
    add("sim/aircraft/view/acf_livery_path",xplmType_Data,0,128);
    add("sim/aircraft/view/acf_author",xplmType_Data,0,128);
    /* Deliberately nonzero NLG index; distinguish all array offsets. */
    for (int j=0; j<3; j++) {
        required(ia[1])->ai[j]=2; required(ia[2])->ai[j]=1;
        required(fa[8])->af[j]=1; required(fa[0])->af[j]=j==2 ? -7 : 3;
        required(fa[3])->af[j]=j==2 ? 1.3f : 1.1f;
        required(fa[4])->af[j]=.4f; required(fa[5])->af[j]=.4f;
    }
    required(ia[3])->ai[2]=1;
    required("sim/aircraft/gear/acf_nw_steerdeg1")->f=65;
    required("sim/aircraft/gear/acf_nw_steerdeg2")->f=10;
    required("sim/flightmodel/weight/m_total")->f=62000;
}

static uint32_t identity[4];
static void publish(const char *label)
{
    nw_publish();
    sdk_ref_t *status=required("bp/anim/nosewheel_rotation_status");
    sdk_ref_t *rate=required("bp/anim/nosewheel_rotation_speed_rad_sec");
    assert(!XPLMCanWriteDataRef(status) && !XPLMCanWriteDataRef(rate));
    int words[17], tail[5]={0};
    assert(XPLMGetDatavi(status,NULL,0,0)==17);
    assert(XPLMGetDatavi(status,words,0,17)==17);
    assert(XPLMGetDatavi(status,tail,14,5)==3 && !memcmp(tail,words+14,3*sizeof(int)));
    assert(words[0]==1 && words[14]==cycle);
    /* Boot entropy is real and independently checked, not compared across processes. */
    assert(!memcmp(words+6,identity,sizeof(identity)));
    printf("status %s",label);
    for (int j=0;j<17;j++) if (j<6 || j>9) printf(" %d",words[j]);
    printf(" rate %a\n",(double)XPLMGetDataf(rate));
}

static void trace_state(const char *label)
{
    printf("state %s %d %d %d %d %d %a %a %a %a %a %zu %u %u %u %u %u\n",
        label,bp.step,bp_started,bp_connected,bp.fast_brake_handoff.phase,
        bp.fast_brakes_relinquished,bp.cur_pos.spd,bp.last_force,bp.motion_integral,
        bp.tug_weight_force,bp_ls.tug ? bp_ls.tug->cur_steer : 0,
        list_count(&bp.segs),brake_writes,zero_brake_writes,steer_writes,leg_writes,force_writes);
    printf("hint %s\n",bp_hint_status_str ? bp_hint_status_str : "-");
    for (anim_t a=0;a<TUG_NUM_ANIMS;a++) {
        sdk_ref_t *r=required(anim[a].name);
        assert(!r->writable);
        printf("anim %s %a\n",r->name,(double)XPLMGetDataf(r));
    }
    publish(label);
}

static void pedals(float left, float right, float park)
{
    required(left_name)->f=pedal_left=left;
    required(right_name)->f=pedal_right=right;
    required(park_name)->f=park;
    required(park_ratio_name)->f=park;
    required(park_valve_name)->i=(park != 0);
    required(park_trap_name)->i=1;
}
static void sample(double speed, double heading, int contact, int friction, double dt)
{
    required("sim/time/total_running_time_sec")->f += (float)dt;
    required("sim/flightmodel/position/psi")->f=(float)heading;
    required("sim/flightmodel/position/local_vx")->f=(float)(speed*sin(DEG2RAD(heading)));
    required("sim/flightmodel/position/local_vz")->f=(float)(-speed*cos(DEG2RAD(heading)));
    required("sim/flightmodel2/gear/on_ground")->ai[2]=contact;
    required("sim/weather/region/runway_friction")->i=friction;
    required("sim/flightmodel/forces/faxil_plug_acf")->d=123.125;
    required("sim/flightmodel/forces/N_plug_acf")->f=17;
    required("sim/flightmodel/forces/M_plug_acf")->f=-19;
    bp.last_pos=bp.cur_pos; bp.last_t=bp.cur_t;
    ++cycle; bp_gather();
    bp.d_t=dt; bp.d_pos.spd=bp.cur_pos.spd-bp.last_pos.spd;
    bp.d_pos.hdg=rel_hdg(bp.last_pos.hdg,bp.cur_pos.hdg);
    bp.d_pos.pos=vect2_sub(bp.cur_pos.pos,bp.last_pos.pos);
}
static void setup(lift_t kind, bool_t fast_handling, bool_t slave, bool_t ignore)
{
    assert(!bp_ls.tug && list_is_empty(&bp.segs));
    fast=fast_handling; slave_mode=slave; cfg_ignore_park_break=ignore;
    bp_hint_status_str=NULL; bp_started=bp_connected=B_TRUE;
    plan_complete=late_plan_requested=B_TRUE; op_complete=B_FALSE;
    pb_set_remote=pb_set_override=B_FALSE;
    pedals(0,0,0); assert(bp_state_init());
    assert(bp.acf.nw_i==2 && bp.acf.n_gear==3 && bp.veh.wheelbase==10);
    tug_t *tug=calloc(1,sizeof(*tug)); assert(tug); bp_ls.tug=tug;
    tug->info=calloc(1,sizeof(*tug->info)); assert(tug->info);
    *tug->info=(tug_info_t){.lift_type=kind,.mass=15000,.max_steer=65,
        .max_fwd_speed=5,.max_TE=180000,.max_tow_fwd_speed=4,.max_tow_rev_speed=2,
        .lift_height=.2,.lift_wall_z=.7,.lift_wall_loc=LIFT_WALL_CENTER,
        .plat_z=-.8,.plat_h=kind==LIFT_WINCH ? .12 : NAN,
        .min_tirrad=.2,.max_tirrad=.7,.max_tirrad_f=.65};
    tug->tirrad=bp.acf.tirrad;
    tug->veh=(vehicle_t){.wheelbase=2.8,.fixed_z_off=-1,.max_steer=65,
        .max_fwd_ang_vel=10,.max_rev_ang_vel=7};
    tug->bar.attached=kind==LIFT_TOWBAR;
    list_create(&tug->segs,sizeof(seg_t),offsetof(seg_t,node));
    seg_t *seg=calloc(1,sizeof(*seg)); assert(seg);
    seg->type=SEG_TYPE_STRAIGHT; seg->end_pos=VECT2(0,12); seg->end_hdg=0;
    list_insert_tail(&bp.segs,seg);
    bp.step=PB_STEP_PUSHING; bp_fast_brake_handoff_reset(&bp.fast_brake_handoff,true);
    bp.anim.nosewheel_rot_spd=0;
    nw_new_operation(B_FALSE); nw_captured();
    if (kind==LIFT_WINCH) {
        bp.anim.nosewheel_rot_spd=.75f; nw_rate_written(NW_WINCH_LOADING);
        publish("winch-rate"); bp.anim.nosewheel_rot_spd=0; nw_phase(NW_LIFTING);
    }
    if (kind!=LIFT_TOWBAR) nw_support_written(bp.acf.nw_len+.2,1,B_FALSE);
    sample(0,0,1,RWY_FRICTION_GOOD,.0625);
    assert(!nearing_end(&bp.cur_pos));
    trace_state("setup");
}

static void physics(void)
{
    puts("case physics"); setup(LIFT_GRAB,B_FALSE,B_FALSE,B_FALSE);
    for (unsigned j=0;j<3;j++) {
        double factor=(double[]){1,1.5,2}[j];
        bp.automatic_push_speed_factor=factor; motion.armed=B_TRUE;
        for (int sign=-1;sign<=1;sign+=2) {
            motion_reset(); motion.armed=B_TRUE; bp.last_force=0;
            bp_ls.tug->pos.hdg=25; bp_ls.tug->pos.spd=sign*1.1*factor;
            bp_ls.tug->cur_steer=12;
            sample(sign*.7*factor,12,1,RWY_FRICTION_MED,.0625);
            sample(sign*.7*factor,12,1,RWY_FRICTION_MED,.0625);
            unsigned before=force_writes, steer=steer_writes, q=quaternion_writes;
            turn_nosewheel(sign*40); push_at_speed(sign*2.7,.25,B_TRUE,B_FALSE);
            assert(force_writes==before+3 && steer_writes==steer+1 && quaternion_writes==q+1);
            assert(isfinite(bp.last_force) && bp.last_force*sign>0);
            trace_state("moving");
            sample(sign*.8*factor,13,0,RWY_FRICTION_POOR,.0625);
            push_at_speed(sign*2.7,.25,B_TRUE,B_FALSE);
            assert(bp.tug_weight_force>0);
            trace_state("no-contact");
            if (factor>1) {
                pedals(.6f,.6f,0); sample(0,13,1,RWY_FRICTION_GOOD,.0625);
                push_at_speed(sign*2,.25,B_TRUE,B_FALSE);
                assert(!bp.last_force && required("sim/flightmodel/forces/faxil_plug_acf")->d==0);
                trace_state("pilot-interrupt"); pedals(0,0,0);
            }
        }
    }
    bp_complete(); assert(!bp_started && !bp_ls.tug && list_is_empty(&bp.segs));
    trace_state("physics-complete");
}

static void fast_disconnect(lift_t kind, bool_t loss, bool_t reconnect)
{
    printf("case fast-disconnect %d %d %d\n",kind,loss,reconnect);
    setup(kind,B_TRUE,B_FALSE,B_FALSE);
    bp.step=PB_STEP_STOPPED; bp.step_start_t=bp.cur_t;
    pedals(.632f,.632f,1); brakes_set(B_TRUE);
    unsigned hold=brake_writes, zeros=zero_brake_writes;
    sample(0,0,1,0,.0625); pb_step_stopped();
    assert(bp.fast_brakes_relinquished && brake_writes==hold);
    for (int j=0;j<3;j++) {
        pedals(.632f,.632f,1); sample(0,0,1,0,.0625); pb_step_stopped();
        assert(bp.step==PB_STEP_STOPPED && brake_writes==hold && zero_brake_writes==zeros);
    }
    trace_state("held-pedals");
    if (loss) {
        pedals(.632f,.632f,0); sample(0,0,1,0,.0625); pb_step_stopped();
        assert(bp.step==PB_STEP_STOPPED && !bp.fast_brakes_relinquished && brake_writes==hold+2);
        trace_state("park-loss");
        pedals(0,0,1); sample(0,0,1,0,.0625); pb_step_stopped();
        assert(bp.step==PB_STEP_STOPPED); hold=brake_writes;
    }
    pedals(0,0,1); sample(0,0,1,0,.0625); pb_step_stopped();
    assert(bp.step==PB_STEP_LOWERING);
    sample(0,0,1,0,.0625); pb_step_lowering();
    assert(bp.step==PB_STEP_UNGRABBING && bp.fast_brake_handoff.phase==BP_FAST_BRAKE_VERIFIED);
    trace_state("lowered");
    pedals(.632f,.632f,1); sample(0,0,1,0,.0625); pb_step_ungrabbing();
    assert(bp.step==PB_STEP_WAITING4OK2DISCO && brake_writes==hold && zero_brake_writes==zeros);
    trace_state("released");
    if (reconnect) {
        sdk_cmd_t *r=recon_cmd; assert(r->handler);
        assert(r->handler(r,xplm_CommandBegin,r->ref)==1);
        (void)r->handler(r,xplm_CommandEnd,r->ref);
        assert(bp.step==PB_STEP_GRABBING && bp.reconnect);
        trace_state("reconnect");
    }
    pedals(0,0,1); bp_complete();
    assert(!bp_started && !bp_connected && !bp_ls.tug && list_is_empty(&bp.segs));
    if (!reconnect) assert(brake_writes==hold && zero_brake_writes==zeros);
    trace_state("complete");
}

static void exceptional_brakes(void)
{
    puts("case classic"); setup(LIFT_GRAB,B_FALSE,B_FALSE,B_FALSE);
    bp.step=PB_STEP_STOPPED; bp.step_start_t=bp.cur_t;
    pedals(0,0,1); sample(0,0,1,0,.0625); pb_step_stopped();
    assert(bp.step==PB_STEP_STOPPED); trace_state("classic-delay");
    sample(0,0,1,0,8); pb_step_stopped(); assert(bp.step==PB_STEP_LOWERING);
    bp_complete(); trace_state("classic-abort");

    puts("case slave"); setup(LIFT_WINCH,B_TRUE,B_TRUE,B_FALSE);
    pb_set_override=pb_set_remote=B_TRUE;
    bp.step=PB_STEP_STOPPED; unsigned writes=brake_writes, wheels=steer_writes;
    sample(0,0,1,0,.0625); pb_step_stopped(); assert(bp.step==PB_STEP_LOWERING);
    sample(0,0,1,0,.0625); pb_step_lowering(); assert(bp.step==PB_STEP_UNGRABBING);
    sample(0,0,1,0,.0625); pb_step_ungrabbing(); bp_complete();
    assert(brake_writes==writes && steer_writes==wheels); trace_state("slave-complete");

    puts("case ignore"); setup(LIFT_GRAB,B_TRUE,B_FALSE,B_TRUE);
    bp.step=PB_STEP_STOPPED; writes=brake_writes;
    sample(0,0,1,0,.0625); pb_step_stopped(); assert(bp.step==PB_STEP_LOWERING);
    assert(brake_writes==writes); bp_complete(); trace_state("ignore-complete");
}

static void lifecycle(void)
{
    dcr_init(); bp_boot_init(); assert(nw_status.boot_ok);
    memcpy(identity,nw_status.boot_token,sizeof(identity));
    assert(live_owners==2); publish("boot");
    bind_controller_refs(); assert(live_commands==3);
    bp_nosewheel_status_enable(); assert(bp_state_init());
    assert(tug_glob_init() && live_owners==2+TUG_NUM_ANIMS && live_commands==4);
    physics(); fast_disconnect(LIFT_GRAB,B_TRUE,B_FALSE);
    fast_disconnect(LIFT_WINCH,B_FALSE,B_TRUE);
    fast_disconnect(LIFT_TOWBAR,B_FALSE,B_FALSE); exceptional_brakes();

    /* Core reload: keep DCR status handles, tear down and recreate actual
     * tug animation registration and command gate owners. */
    sdk_ref_t *old_lift=required("bp/anim/lift"), *old_status=required("bp/anim/nosewheel_rotation_status");
    bp_nosewheel_status_invalidate(BP_NW_CORE_RELOAD); publish("reload-invalid");
    tug_glob_fini(); assert(live_owners==2 && !old_lift->active && live_commands==3);
    bp_cache_unregister_command(disco_cmd,disco_handler,1);
    bp_cache_unregister_command(recon_cmd,recon_handler,1);
    bp_cache_unregister_command(clear_ack_cmd,clear_ack_handler,1);
    assert(!live_commands);
    bind_controller_refs(); bp_nosewheel_status_enable(); assert(bp_state_init());
    assert(tug_glob_init()); assert(required("bp/anim/lift")!=old_lift);
    assert(required("bp/anim/nosewheel_rotation_status")==old_status);
    trace_state("reload-ready");
    tug_glob_fini(); bp_shut_fini();
    bp_cache_unregister_command(disco_cmd,disco_handler,1);
    bp_cache_unregister_command(recon_cmd,recon_handler,1);
    bp_cache_unregister_command(clear_ack_cmd,clear_ack_handler,1);
    dcr_fini(); assert(!live_commands && !live_owners && !old_status->active && !audio_owner);
    dcr_fini(); tug_glob_fini(); list_destroy(&bp.segs);
    puts("lifecycle clean");
}

int main(int argc, char **argv)
{
#if IBM
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
    setvbuf(stdout, NULL, _IOLBF, 0);
    log_init(fixture_log,"controller"); simulator_refs();
    if (argc==2 && !strcmp(argv[1],"--missing-required")) {
        required(left_name)->active=0; bind_controller_refs(); return 0;
    }
    assert(argc==1);
    bp_conf=conf_create_empty(); assert(bp_conf);
    lifecycle(); conf_free(bp_conf); log_fini();
    return 0;
}
