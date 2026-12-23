#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int bool_t;
#define B_FALSE 0
#define B_TRUE 1
#define ASSERT assert
#define BP_ERROR_LOG ""
#define logMsg(...) ((void)0)
#define safe_malloc malloc
#define safe_calloc calloc

#include "aircraft_visibility_types.inc"

typedef void *XPLMDataRef;
typedef int XPLMDataTypeID;
enum { xplmType_Int = 1, xplmType_Float = 2, xplmType_Double = 4 };
enum { BP_NW_NONE, BP_NW_SOFT_END, BP_NW_HARD_ABORT };
static struct { int reason; } nw_status;
static struct { acf_t acf; } bp;
static struct { double mtow; } drs;
static bool_t inited, bp_started, classic, stopped = B_TRUE, visible, squares;
static int ref_type, sdk_reads, engine_reads, model_reads;
static bool_t ref_available;
static double mass;
static const char *model_path = "";

static XPLMDataRef XPLMFindDataRef(const char *name) {
    assert(!strcmp(name, "sim/aircraft/weight/acf_m_max"));
    return ref_available ? &mass : NULL;
}
static XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef ref) {
    assert(ref == &mass);
    return ref_type;
}
static double XPLMGetDatad(XPLMDataRef ref) {
    assert(ref == &mass); sdk_reads++; return mass;
}
static float XPLMGetDataf(XPLMDataRef ref) { return (float)XPLMGetDatad(ref); }
static int XPLMGetDatai(XPLMDataRef ref) { return (int)XPLMGetDatad(ref); }
static double dr_getf(const double *ref) {
    assert(inited && ref == &drs.mtow); engine_reads++; return *ref;
}
static void XPLMGetNthAircraftModel(int index, char *name, char *path) {
    assert(index == 0); model_reads++;
    snprintf(name, 512, "fixture.acf");
    snprintf(path, 512, "%s", model_path);
}
static size_t test_strlcpy(char *dest, const char *src, size_t size) {
    snprintf(dest, size, "%s", src); return strlen(src);
}
#undef strlcpy
#define strlcpy test_strlcpy
static void nw_reset_basis(void) {}
static void bp_nosewheel_status_invalidate(int reason) { (void)reason; }
static void ground_ops_ui_set_legacy_visibility(bool_t value) { visible = value; }
static void ground_ops_ui_set_aircraft_eligible(bool_t value) { (void)value; }
static void main_intf_update_automation(void) {}
static int bp_get_interface_mode(void) { return classic; }
static bool_t bp_interface_mode_uses_legacy_magic_squares(int mode) { return mode; }
static bool_t acf_on_gnd_stopped(const char **reason) { (void)reason; return stopped; }
static bool_t get_pref_widget_status(void) { return B_FALSE; }
static void main_intf_hide(void) { squares = B_FALSE; }
static void main_intf_show(void) { squares = B_TRUE; }

#include "aircraft_visibility.inc"

static void write_acf(const char *path, const char *properties, bool_t complete) {
    FILE *f = fopen(path, "w");
    assert(f != NULL);
    assert(fprintf(f, "I\n1200 Version\nPROPERTIES_BEGIN\n%s%s", properties,
                   complete ? "PROPERTIES_END\n" : "") > 0);
    assert(fclose(f) == 0);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    const char *airliner = argv[1], *other = argv[2];
    main_intf(B_FALSE);
    assert(!visible && !squares && !sdk_reads && !engine_reads && !model_reads);
    ref_available = B_TRUE;
    assert(!acf_is_airliner() && !sdk_reads);
    ref_type = xplmType_Float;
    mass = 1157;
    classic = B_TRUE;
    main_intf(B_FALSE);
    assert(!visible && !squares && !model_reads && !engine_reads);
    mass = NAN;
    assert(!acf_is_airliner() && !model_reads);
    mass = 7000;
    assert(!acf_is_airliner());
    model_path = airliner;
    assert(!acf_is_airliner()); /* Missing ACF must not be cached. */
    write_acf(airliner, "P acf/_is_airliner 1\n", B_FALSE);
    assert(!acf_is_airliner() && idle_aircraft.path[0] == '\0');
    write_acf(airliner, "P acf/_is_airliner 1\nP acf/_is_general_aviation 1\n", B_TRUE);
    main_intf(B_FALSE);
    assert(visible && squares && !engine_reads);
    assert(remove(airliner) == 0);
    assert(acf_is_airliner()); /* Successful read stays cached. */
    fini_idle();             /* Same-path aircraft reload invalidates it. */
    assert(!acf_is_airliner());
    write_acf(airliner, "P acf/_is_airliner 1\n", B_TRUE);
    assert(acf_is_airliner());
    ref_type = xplmType_Int;
    assert(acf_is_airliner());
    ref_type = xplmType_Double;
    assert(acf_is_airliner());
    write_acf(other, "P acf/_is_general_aviation 1\n", B_TRUE);
    model_path = other;
    assert(!acf_is_airliner());
    model_path = airliner;
    assert(acf_is_airliner());
    const char *excluded[] = {"is_experimental", "is_glider", "is_helicopter",
        "is_military", "is_sci_fi", "is_ultralight", "is_vtol", "fly_like_a_helo"};
    for (unsigned i = 0; i < sizeof(excluded)/sizeof(excluded[0]); i++) {
        char flag[128];
        snprintf(flag, sizeof(flag), "P acf/_is_airliner 1\nP acf/_%s 1\n", excluded[i]);
        write_acf(airliner, flag, B_TRUE);
        fini_idle();
        assert(!acf_is_airliner());
    }
    write_acf(airliner, "P acf/_is_airliner 1\n", B_TRUE);
    assert(read_acf_file_info());
    inited = B_TRUE;
    drs.mtow = 65000;
    ref_available = B_FALSE;
    int sdk_before = sdk_reads, model_before = model_reads;
    assert(acf_is_airliner() && engine_reads == 1);
    bp.acf.model_flags.is_military = B_TRUE;
    assert(!acf_is_airliner());
    assert(sdk_reads == sdk_before && model_reads == model_before);
    inited = B_FALSE;
    bp_started = B_TRUE;
    main_intf(B_FALSE);
    assert(visible && squares);
    assert(sdk_reads == sdk_before && model_reads == model_before);
    puts("Aircraft visibility: cold start, missing/invalid datarefs, GA/airliner, cache, reload, switch and active parity passed");
    return 0;
}
