#include "airport_cache_service.h"
#include "interface_mode.h"

#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int bool_t;
typedef int dr_t;
typedef int XPLMPluginID;
typedef const char *XPLMCommandRef;
typedef float (*flight_loop_t)(float, float, int, void *);
#define B_FALSE 0
#define B_TRUE 1
#define ASSERT assert
#define VERIFY assert
#define ASSERT3U(a, op, b) assert((a) op (b))
#define UNUSED(x) ((void)(x))
#define _(s) (s)
#define BP_INFO_LOG ""
#define BP_ERROR_LOG ""
#define BP_WARN_LOG ""
static const char *summary;
static int summary_logs, ready_logs;
static void logMsg(const char *fmt, ...)
{
    char line[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    if (summary && strstr(line, summary)) ++summary_logs;
    if (!strcmp(line, "Airport cache: Airport cache ready")) ++ready_logs;
}
#define STATUS_CHECK_INTVAL 1
enum { COUPLED_STATE_OFF, COUPLED_STATE_SLAVE, COUPLED_STATE_MASTER };
enum { BP_NW_AIRCRAFT_RESET = 4, BP_NW_PROVIDER_DISABLED,
    BP_NW_CORE_RELOAD, BP_NW_INITIALIZATION_FAILED };
enum { XPLM_MSG_PLANE_LOADED = 102, XPLM_MSG_AIRPORT_LOADED = 103,
    XPLM_MSG_PLANE_UNLOADED = 106 };

/* A destroyed menu is never recycled in a test case. Invalid SDK calls,
 * duplicate registration and out-of-order resource release are observable. */
typedef struct {
    int live, count, enabled[32];
} menu_t, *XPLMMenuID;
static menu_t plugins = { .live = 1 }, menus[16];
static int menu_allocated, live_menus, fail_menu_creation;
static bool_t inited, cache_shell_enabled, cache_plane_unloaded;
static int cache_ready_value, cache_attempts, cache_menu_item, cache_status_item;
static bool_t pending_slave_valid, pending_slave_value, cache_force, force_reload_rqst;
static uint64_t cache_retry_after, now;
static char cache_status[512], plugin_binary[512] = "/fake/BetterPushback.xpl";
static XPLMMenuID cache_menu, root_menu;
static bp_airport_cache_service_t *cache_service, *cache_retiring;
static bp_airport_catalog_t *airportdb;
static bool_t bp_started, bp_connected, planner_open, op_complete, plan_complete, slave_mode;
static bool_t prefs_enable, stop_pb_plan_enable, stop_pb_enable, conn_first_enable;
static bool_t cab_cam_enable, start_pb_plan_enable, start_pb_enable;
static bool_t pref_widget_active_status, reload_rqst, interface_mode_change_rqst;
static bool_t legacy_magic_squares_reposition_rqst, tug_starts_next_plane, tug_auto_start;
static bp_interface_mode_t interface_mode, requested_interface_mode;
static int plugins_menu_item, start_pb_plan_menu_item, stop_pb_plan_menu_item;
static int conn_first_menu_item, start_pb_menu_item, stop_pb_menu_item, cab_cam_menu_item;
static int ground_ops_show_hide_menu_item, ground_ops_expand_collapse_menu_item;
static int prefs_menu_item, reload_menu_item, rebuild_cache_menu_item;
static char bp_tug_name[64];
static const char *bp_xpdir;
static char xpdir[512], plugindir[512] = "Resources/plugins/BetterPushback";
static int bp_xp_ver = 12000;
static void *reload_floop_ID = &plugins;
static XPLMCommandRef start_cam = "planner", stop_cam = "close planner", conn_first = "connect";
static XPLMCommandRef start_pb = "start", stop_pb = "stop", pause_pb = "pause", cab_cam = "cab";
static XPLMCommandRef ground_ops_show_hide = "show", ground_ops_expand_collapse = "expand";
static XPLMCommandRef pref_cmd = "preferences", reload_cmd = "reload", rebuild_cache_cmd = "rebuild";
static bool_t smartcopilot_present, sharedflight_present;
static dr_t smartcopilot_state, sharedflight_state;
static int sc_role = -1, sf_role = -1, author_available = 1;

static bool_t cfg_ok = 1, tug_ok = 1, ui_ok = 1, retirement_ready = 1;
static int configured_mode, conf_storage, *bp_conf = &conf_storage;
static int shell_handlers, poll_registered, status_registered, scheduled;
static int tug_live, cab_live, ui_live, ui_enabled, ff_live, nw_enabled, prefs_live;
static int tug_inits, tug_finis, cab_inits, cab_finis, ui_inits, ui_finis;
static int ff_inits, ff_finis, bp_finis, cfg_cleanups, context_resets, camera_cancels;
static bool_t start_after_cam, late_plan_requested, manual_active;
static int shutdown_camera_cancels, manual_stops;
static int service_starts, service_destroys, service_cancels, catalog_destroys;
static int catalog_live, last_nw_reason;
struct bp_airport_cache_service { bp_airport_cache_state_t state; int live, cancelled; };
struct bp_airport_catalog { int unused; };
static struct bp_airport_cache_service service;
static struct bp_airport_catalog catalog;

static bool_t bp_priv_enable(void), bp_priv_activate(void);
static void bp_priv_disable(void);
static struct { void *wing_walker; } bp_ls;
static void wing_walker_cancel_departure(void) {}
static void wing_walker_free(void *walker) { assert(walker == NULL); }
#define XPLM_MSG_PLANE_CRASHED 101
#define XPLM_MSG_SCENERY_LOADED 104
static float airport_cache_poll(float, float, int, void *);

static size_t fixture_strlcpy(char *dst, const char *src, size_t n)
{
    size_t len = strlen(src);
    if (n) { size_t k = len < n - 1 ? len : n - 1; memcpy(dst, src, k); dst[k] = 0; }
    return len;
}
#undef strlcpy
#define strlcpy fixture_strlcpy
static XPLMMenuID XPLMFindPluginsMenu(void) { return &plugins; }
static int append_item(XPLMMenuID menu)
{
    assert(menu && menu->live && menu->count < 32);
    return menu->count++;
}
static int XPLMAppendMenuItem(XPLMMenuID menu, const char *name, void *ref, int flags)
{ assert(name); UNUSED(ref); UNUSED(flags); return append_item(menu); }
static int XPLMAppendMenuItemWithCommand(XPLMMenuID menu, const char *name, XPLMCommandRef cmd)
{ assert(name && cmd); return append_item(menu); }
static void XPLMAppendMenuSeparator(XPLMMenuID menu) { (void)append_item(menu); }
static XPLMMenuID XPLMCreateMenu(const char *name, XPLMMenuID parent, int item,
    void (*cb)(void *, void *), void *ref)
{
    assert(name && parent == &plugins && item >= 0 && item < parent->count && cb);
    UNUSED(ref);
    if (fail_menu_creation) { fail_menu_creation = 0; return NULL; }
    assert(menu_allocated < 16 && !live_menus);
    menu_t *menu = &menus[menu_allocated++];
    menu->live = 1; ++live_menus;
    return menu;
}
static void XPLMDestroyMenu(XPLMMenuID menu)
{ assert(menu && menu->live && menu != &plugins); menu->live = 0; --live_menus; }
static void XPLMRemoveMenuItem(XPLMMenuID menu, int item)
{ assert(menu == &plugins && item == menu->count - 1 && !live_menus); --menu->count; }
static void XPLMEnableMenuItem(XPLMMenuID menu, int item, int enabled)
{ assert(menu && menu->live && item >= 0 && item < menu->count); menu->enabled[item] = enabled; }
static void XPLMSetMenuItemName(XPLMMenuID menu, int item, const char *name, int english)
{ assert(menu && menu->live && item >= 0 && item < menu->count && name); UNUSED(english); }
static void menu_cb(void *menu, void *item) { UNUSED(menu); UNUSED(item); }
static float status_check(float a, float b, int c, void *d)
{ UNUSED(a); UNUSED(b); UNUSED(c); UNUSED(d); return 1; }
static int *loop_slot(flight_loop_t fn)
{ assert(fn == airport_cache_poll || fn == status_check); return fn == airport_cache_poll ? &poll_registered : &status_registered; }
static void XPLMRegisterFlightLoopCallback(flight_loop_t fn, float interval, void *ref)
{ int *p = loop_slot(fn); assert(!*p && !ref && interval != 0); *p = 1; }
static void XPLMUnregisterFlightLoopCallback(flight_loop_t fn, void *ref)
{ int *p = loop_slot(fn); assert(*p && !ref); *p = 0; }
static void XPLMScheduleFlightLoop(void *id, float interval, int relative)
{ assert(id == reload_floop_ID && interval == -1 && relative); ++scheduled; }
static int XPLMGetMyID(void) { return 1; }
static void XPLMDisablePlugin(int id) { assert(id == 1); bp_priv_disable(); }
static void XPLMSpeakString(const char *s) { assert(s); }
static void XPLMEnableFeature(const char *f, int on) { assert(f && on); }
static void cache_command_handlers(bool_t install)
{ assert(shell_handlers != install); shell_handlers = install; }

static void acfutils_xlate_fini(void) {}
static bool_t acfutils_xlate_init(const char *file) { assert(file); return 1; }
static int XPLMGetLanguage(void) { return 0; }
static const char *acfutils_xplang2code(int lang) { UNUSED(lang); return "en"; }
static bool_t conf_get_str(int *conf, const char *key, const char **out)
{ assert(conf && key && out); return 0; }
static void bp_conf_fini(void) { bp_conf = NULL; prefs_live = 0; }
static bool_t bp_conf_init(void) { bp_conf = cfg_ok ? &conf_storage : NULL; return cfg_ok; }
static bool_t conf_get_i(int *conf, const char *key, int *out)
{ assert(conf && !strcmp(key, BP_INTERFACE_MODE_CONFIG_KEY)); *out = configured_mode; return 1; }
static bool_t conf_get_b(int *conf, const char *key, bool_t *out)
{ assert(conf && key); *out = 0; return 1; }
static bool_t conf_set_i(int *conf, const char *key, int value)
{ assert(conf && key); UNUSED(value); return 1; }
static void cfg_cleanup(void) { assert(!cache_ready_value); prefs_live = 0; ++cfg_cleanups; }
static bool_t apply_interface_mode(bp_interface_mode_t mode) { UNUSED(mode); assert(0); return 0; }
static void main_intf_reposition(void) { assert(0); }
static void main_intf_hide(void) { assert(inited && !cache_ready_value); }
static void bp_trace_reset(void) {}
static void emergency_tow_reset(void) { assert(airportdb); }
static void ground_ops_ui_reset_context(void) { assert(airportdb); ++context_resets; }
static void cab_view_init(void) { assert(!cab_live && airportdb); cab_live = 1; ++cab_inits; }
static void cab_view_fini(void) { assert(cab_live); cab_live = 0; ++cab_finis; }
static bool_t tug_glob_init(void)
{ assert(!tug_live && cab_live && !cache_ready_value); ++tug_inits; return tug_live = tug_ok; }
static void tug_glob_fini(void) { if (tug_live) { tug_live = 0; ++tug_finis; } }
static void ground_ops_ui_set_enabled(bool_t enabled) { ui_enabled = enabled; }
static bool_t ground_ops_ui_is_enabled(void) { return ui_enabled; }
static bool_t ground_ops_ui_init(void)
{ assert(tug_live && !ui_live && !cache_ready_value); ++ui_inits; ui_live = 1; return ui_ok; }
static void ground_ops_ui_fini(void) { if (ui_live) { ui_live = 0; ++ui_finis; } }
static void bp_cam_cancel(void)
{
    assert(inited && airportdb);
    ++camera_cancels;
    planner_open = 0;
}
static void bp_cam_cancel_for_disable(void)
{
    assert(inited && airportdb && tug_live);
    ++shutdown_camera_cancels;
    planner_open = 0;
}
static void bp_fini(void)
{
    assert(inited && airportdb && tug_live && !planner_open);
    ++bp_finis;
}
static void manual_bp_stop(void) { assert(tug_live); manual_active = 0; ++manual_stops; }
static bool_t dr_find(dr_t *dr, const char *name)
{
    if (!strcmp(name, "scp/api/ismaster")) { *dr = sc_role; return sc_role >= 0; }
    if (!strcmp(name, "SharedFlight/is_pilot_flying")) { *dr = sf_role; return sf_role >= 0; }
    assert(!strcmp(name, "sim/aircraft/view/acf_author")); *dr = 0; return author_available;
}
static int dr_geti(dr_t *dr) { return *dr; }
static bool_t ff_a320_intf_init(void)
{ assert(airportdb && !cache_plane_unloaded); if (ff_live) return 0; ff_live = 1; ++ff_inits; return 1; }
static void ff_a320_intf_fini(void) { if (ff_live) { ff_live = 0; ++ff_finis; } }
static void bp_nosewheel_status_invalidate(int reason)
{ last_nw_reason = reason; if (reason != BP_NW_AIRCRAFT_RESET) nw_enabled = 0; }
static void bp_nosewheel_status_enable(void)
{ assert(inited && airportdb && status_registered && !cache_ready_value); nw_enabled = 1; }
static uint64_t nanoclock(void) { return now; }

bp_airport_cache_service_t *bp_airport_cache_start(const char *root, const char *binary, int force)
{
    assert(root && binary && !service.live && !inited && !cache_ready_value);
    UNUSED(force); service = (struct bp_airport_cache_service){
        summary ? BP_CACHE_READY : BP_CACHE_PENDING, 1, 0 };
    ++service_starts; return &service;
}
bp_airport_cache_state_t bp_airport_cache_poll(bp_airport_cache_service_t *s, bp_airport_catalog_t **result)
{
    assert(s == &service && s->live && !s->cancelled && !airportdb);
    *result = NULL;
    if (s->state == BP_CACHE_READY) { assert(!catalog_live); catalog_live = 1; *result = &catalog; }
    return s->state;
}
const char *bp_airport_cache_message(const bp_airport_cache_service_t *s)
{ assert(s == &service && s->live); return summary ? summary : "fixture progress"; }
const char *bp_airport_cache_prepared_message(const bp_airport_cache_service_t *s)
{ return s->state == BP_CACHE_READY ? bp_airport_cache_message(s) : NULL; }
void bp_airport_cache_cancel(bp_airport_cache_service_t *s)
{ assert(s == &service && s->live && !s->cancelled); s->cancelled = 1; ++service_cancels; }
int bp_airport_cache_retired(bp_airport_cache_service_t *s)
{ assert(s == &service && s->live && s->cancelled); return retirement_ready; }
void bp_airport_cache_destroy(bp_airport_cache_service_t *s)
{
    if (!s) return;
    assert(s == &service && s->live);
    assert(!cache_shell_enabled || (s->cancelled && retirement_ready));
    assert(!cache_ready_value || (s->cancelled && retirement_ready));
    s->live = 0; ++service_destroys;
}
void bp_airport_catalog_destroy(bp_airport_catalog_t *db)
{ if (db) { assert(db == &catalog && catalog_live && !cache_ready_value); catalog_live = 0; ++catalog_destroys; } }

/* All native tug file operations are confined to the runner's temp directory. */
static char *mkpathname(const char *root, ...)
{
    const char *part, *last = NULL;
    va_list ap; va_start(ap, root);
    while ((part = va_arg(ap, const char *)) != NULL) last = part;
    va_end(ap); assert(last && !strchr(last, '/'));
    size_t n = strlen(root) + strlen(last) + 2;
    char *path = malloc(n); assert(path); snprintf(path, n, "%s/%s", root, last);
    return path;
}
static bool_t file_exists(const char *path, void *unused)
{ UNUSED(unused); FILE *f = fopen(path, "rb"); if (!f) return 0; fclose(f); return 1; }
static bool_t remove_file(const char *path, bool_t recursive)
{ assert(!recursive); return remove(path) == 0; }

#include "airport_cache_activation.inc"

static void assert_shell(void)
{
    assert(cache_shell_enabled && cache_menu && cache_menu->live && !inited && !cache_ready_value);
    assert(shell_handlers && poll_registered && !status_registered && live_menus == 1);
    assert(!cab_live && !tug_live && !ui_live && !ff_live && !nw_enabled && !catalog_live);
}
static void assert_disabled(void)
{
    assert(!cache_shell_enabled && !inited && !cache_ready_value && !cache_menu);
    assert(!cache_service && !cache_retiring && !service.live && !airportdb && !catalog_live);
    assert(!shell_handlers && !poll_registered && !status_registered && !live_menus && !plugins.count);
    assert(!cab_live && !tug_live && !ui_live && !ff_live && !nw_enabled && !prefs_live);
    assert(!pending_slave_valid && !get_pref_widget_status() && !reload_rqst);
}
static void enable_shell(void)
{ assert(XPluginEnable()); assert_shell(); assert(!tug_inits || tug_finis <= tug_inits); }
static float poll_cache(void) { return airport_cache_poll(0, 0, 0, NULL); }
static void assert_ready(void)
{
    assert(cache_ready_value == 1 && inited && airportdb == &catalog && catalog_live);
    assert(!cache_menu && root_menu && root_menu->live && live_menus == 1 && status_registered);
    assert(shell_handlers && tug_live && cab_live && nw_enabled && !pending_slave_valid);
    assert(!bp_started && !bp_connected && !planner_open && !plan_complete && !op_complete);
    for (size_t i = 0; i < sizeof(bp_tug_name); ++i) assert(!bp_tug_name[i]);
}
static void ready(void)
{ service.state = BP_CACHE_READY; assert(poll_cache() == 0); assert_ready(); }
static void request_role(int role) { assert(cache_slave_write(NULL, &role)); }
static void reload(void)
{ bp_sched_reload(); assert(reload_rqst && scheduled); assert(bp_do_reload(0, 0, 0, NULL) == 0); assert_shell(); }
static void write_file(const char *name, const char *value)
{ FILE *f = fopen(name, "wb"); assert(f && fputs(value, f) >= 0 && fclose(f) == 0); }
static void expect_file(const char *name, const char *value)
{ char buf[64]; FILE *f = fopen(name, "rb"); assert(f && fgets(buf, sizeof(buf), f)); assert(!strcmp(buf, value)); fclose(f); }

int main(int argc, char **argv)
{
    assert(argc == 3); const char *test = argv[1]; bp_xpdir = argv[2];
    assert(strlcpy(xpdir, bp_xpdir, sizeof(xpdir)) < sizeof(xpdir));
    printf("Activation case: %s\n", test); fflush(stdout);
    if (!strcmp(test, "early-hit") || !strcmp(test, "early-built")) {
        summary = !strcmp(test, "early-hit") ? "Airport cache HIT: total 658 ms" :
            "Airport cache built: total 715 ms";
        enable_shell();
        assert(summary_logs == 1 && !ready_logs);
        assert(!strcmp(cache_status, "Checking airport cache"));
        now += 506000000000ULL;
        assert(poll_cache() == 0); assert_ready();
        assert(summary_logs == 1 && ready_logs == 1);
    } else if (!strcmp(test, "config-failure-retry")) {
        cfg_ok = 0; assert(!XPluginEnable()); assert_disabled();
        cfg_ok = 1; enable_shell(); ready();
    } else if (!strcmp(test, "shell-menu-failure")) {
        fail_menu_creation = 1; assert(!XPluginEnable()); assert_disabled();
        assert(!service_starts && !tug_inits);
        enable_shell(); ready();
    } else if (!strcmp(test, "xp11-owned") || !strcmp(test, "xp11-unowned")) {
        const char *obj = "Tug_GT110.obj", *bak = "Tug_GT110-BetterPushback-backup.obj";
        bool_t preexisting = !strcmp(test, "xp11-unowned"); bp_xp_ver = 11000;
        write_file(obj, "original"); if (preexisting) write_file(bak, "foreign");
        enable_shell(); expect_file(bak, preexisting ? "foreign" : "original");
        expect_file(obj, preexisting ? "original" : "A\n");
        service.state = BP_CACHE_FAILED; assert(poll_cache() == 0); assert_shell();
        expect_file(obj, "original");
        assert(file_exists(bak, NULL) == preexisting);
        if (preexisting) expect_file(bak, "foreign");
    } else {
        enable_shell();
        if (!strcmp(test, "pending-disable")) {
            request_role(1); XPluginReceiveMessage(0, XPLM_MSG_PLANE_LOADED, NULL);
            assert(!context_resets && !ff_inits && !cab_inits && !tug_inits);
        } else if (!strcmp(test, "ready-then-pending-disable")) {
            ready(); XPluginDisable(); assert_disabled();
            enable_shell(); assert(tug_inits == 1 && cab_inits == 1 && service_starts == 2);
        } else if (!strcmp(test, "active-session-disable")) {
            ready();
            planner_open = start_after_cam = late_plan_requested = 1;
            manual_active = 1;
            XPluginDisable(); assert_disabled();
            assert(shutdown_camera_cancels == 1 && manual_stops == 1);
            assert(!planner_open && !start_after_cam && !late_plan_requested && !manual_active);
            enable_shell(); ready();
            assert(!planner_open && !start_after_cam && !late_plan_requested && !manual_active);
        } else if (!strcmp(test, "ready-reload")) {
            request_role(1); ready(); assert(slave_mode);
            reload(); assert(!slave_mode && catalog_destroys == 1 && service_starts == 2);
            assert(tug_inits == tug_finis && cab_inits == cab_finis && bp_finis == 1);
            ready(); assert(!slave_mode && tug_inits == 2 && cab_inits == 2);
        } else if (!strcmp(test, "busy-retry")) {
            request_role(1); service.state = BP_CACHE_BUSY;
            assert(poll_cache() == -1); assert_shell();
            assert(!cache_service && service_destroys == 1 && !tug_inits);
            assert(cache_retry_after == 500000000ULL);
            now = cache_retry_after - 1;
            assert(poll_cache() == -1 && service_starts == 1);
            request_role(0); now++;
            assert(poll_cache() == -1 && service_starts == 2);
            service.state = BP_CACHE_BUSY;
            assert(poll_cache() == -1 && service_destroys == 2);
            assert(cache_retry_after == now + 1000000000ULL);
            now = cache_retry_after;
            assert(poll_cache() == -1 && service_starts == 3);
            ready(); assert(!slave_mode && service_destroys == 3 && tug_inits == 1);
        } else if (!strcmp(test, "retiring-disable")) {
            retirement_ready = 0; bp_sched_reload();
            assert(cache_retiring && !cache_service && service_cancels == 1);
            assert(poll_cache() == -1 && !inited && service_destroys == 0);
        } else if (!strcmp(test, "ready-retirement")) {
            retirement_ready = 0; service.state = BP_CACHE_READY;
            assert(poll_cache() == -1); assert_ready();
            assert(cache_retiring && !cache_service && !service_destroys);
            assert(poll_cache() == -1); assert_ready();
            retirement_ready = 1; assert(poll_cache() == 0); assert_ready();
            assert(!cache_retiring && service_destroys == 1 && tug_inits == 1);
        } else if (!strcmp(test, "tug-failure-retry")) {
            request_role(1); tug_ok = 0; service.state = BP_CACHE_READY;
            assert(poll_cache() == 0); assert_shell();
            assert(catalog_destroys == 1 && cab_inits == cab_finis && !pending_slave_valid);
            assert(last_nw_reason == BP_NW_INITIALIZATION_FAILED);
            tug_ok = 1; reload(); ready(); assert(!slave_mode && tug_inits == 2);
        } else if (!strcmp(test, "core-menu-failure")) {
            fail_menu_creation = 1; service.state = BP_CACHE_READY;
            assert(poll_cache() == 0); assert_shell(); assert(catalog_destroys == 1);
            assert(tug_inits == tug_finis && cab_inits == cab_finis && !ff_inits);
            reload(); ready(); assert(tug_inits == 2 && cab_inits == 2);
        } else if (!strcmp(test, "aircraft-unload-reload")) {
            XPluginReceiveMessage(0, XPLM_MSG_PLANE_UNLOADED, NULL);
            assert(cache_plane_unloaded && !ff_inits && !context_resets);
            reload(); assert(cache_plane_unloaded); ready(); assert(!ff_inits);
            XPluginReceiveMessage(0, XPLM_MSG_PLANE_LOADED, NULL);
            assert(!cache_plane_unloaded && ff_inits == 1 && context_resets == 2 && camera_cancels == 1);
        } else {
            request_role(1); memset(bp_tug_name, 'x', sizeof(bp_tug_name));
            assert(cache_operation_write(NULL, NULL));
            if (!strcmp(test, "known-master")) sc_role = COUPLED_STATE_MASTER;
            if (!strcmp(test, "known-slave")) { sc_role = COUPLED_STATE_MASTER; sf_role = COUPLED_STATE_SLAVE; request_role(0); }
            if (!strcmp(test, "latest-explicit-role")) request_role(0);
            if (!strcmp(test, "classic")) configured_mode = BP_INTERFACE_MODE_LEGACY_MAGIC_SQUARES;
            if (!strcmp(test, "ui-fallback")) ui_ok = 0;
            ready();
            assert(slave_mode == (strcmp(test, "known-master") && strcmp(test, "latest-explicit-role")));
            assert(!cache_operation_write(NULL, NULL)); assert(ff_inits == 1 && context_resets == 1);
            if (!strcmp(test, "classic") || !strcmp(test, "ui-fallback")) {
                assert(interface_mode == BP_INTERFACE_MODE_LEGACY_MAGIC_SQUARES && !ui_enabled && !ui_live);
            } else assert(ui_live && ui_enabled);
            if (!strcmp(test, "ready-disable")) { set_pref_widget_status(1); prefs_live = 1; }
            assert(poll_cache() == 0 && tug_inits == 1 && cab_inits == 1);
        }
    }
    XPluginDisable(); assert_disabled();
    int released = catalog_destroys + service_destroys + tug_finis + cab_finis + ff_finis;
    XPluginDisable(); assert_disabled();
    assert(released == catalog_destroys + service_destroys + tug_finis + cab_finis + ff_finis);
    puts("PASS"); return 0;
}
