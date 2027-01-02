/* This fixture compiles as C++ to exercise the real SettingsWindow method. */
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <map>
#include <sys/stat.h>
#include <vector>
#include "pushback_speed.h"

typedef bool bool_t;
typedef int bp_interface_mode_t;
#define B_FALSE false
#define B_TRUE true
#define UNUSED(x) (void)(x)
#define ASSERT(x) assert(x)
#define VERIFY(x) assert(x)
#define BP_WARN_LOG ""
#define BP_INFO_LOG ""
#define BP_ERROR_LOG ""
#define CONF_DIRS bp_xpdir, "Output", "preferences"
#define CONF_FILENAME "BetterPushback.cfg"
#define BP_INTERFACE_MODE_CONFIG_KEY "interface_mode"
#define BP_NW_CORE_RELOAD 1
#define logMsg(...) ((void)0)
#define _(message) (message)

static bool bp_started, planner_open, pref_active, reload_rqst;
static bool interface_mode_change_rqst, legacy_magic_squares_reposition_rqst;
static bool inited = true;
static bool cache_shell_enabled = true, cache_ready_value = true;
static bool force_reload_rqst, pending_slave_valid;
static uint64_t cache_retry_after;
static bool retirement_complete = true;
static unsigned retire_requests;
static void cache_retire_active() { ++retire_requests; }
static bool cache_finish_retirement() { return retirement_complete; }
static int requested_interface_mode, interface_mode;
static int configuration;
static int *bp_conf = &configuration;
static void *reload_floop_ID = &bp_conf;
static unsigned writes, saves, schedules, invalidations, disables, enables;
static unsigned hides, repositions;
static unsigned sdk_disables, spoken;
static bool enable_success = true, sdk_enabled = true;
static bool get_pref_widget_status() { return pref_active; }
static void set_pref_widget_status(bool active) { pref_active = active; }
static bool apply_interface_mode(int) { return true; }
static bool bp_interface_mode_uses_legacy_magic_squares(int) { return true; }
static void main_intf_reposition() { repositions++; }
static void conf_set_i(int *, const char *, int) { writes++; }
static int update_setting = -1;
static unsigned update_requests;
static struct {
    bool new_version_available;
    char version[32];
} gitHubVersion;
static void fetchGitVersion() {
    ++update_requests;
    gitHubVersion.new_version_available = true;
    std::strcpy(gitHubVersion.version, "v1.19");
}
static bool conf_get_b(int *, const char *key, bool *value) {
    assert(!std::strcmp(key, "automatic_update_check"));
    if (update_setting < 0) return false;
    *value = update_setting != 0;
    return true;
}
static void conf_set_b(int *, const char *key, bool value) {
    ++writes;
    if (!std::strcmp(key, "automatic_update_check")) update_setting = value;
}
static std::map<std::string, std::string> saved_tugs;
static std::string aircraft = "B738.acf";
static void XPLMGetNthAircraftModel(int index, char *name, char *path) {
    assert(index == 0);
    std::strcpy(name, aircraft.c_str());
    std::strcpy(path, aircraft.c_str());
}
static const char *bp_xpdir;
static const char *bp_plugindir = "plugin";
static char *mkpathname(const char *a, const char *b, const char *c,
                        const char *d, const char *) {
    return strdup((std::string(a) + "/" + b + "/" + c + "/" + d).c_str());
}
static char *mkpathname(const char *a, const char *b, const char *c,
                        const char *) {
    return strdup((std::string(a) + "/" + b + "/" + c).c_str());
}
static bool_t file_exists(const char *path, bool_t *isdir) {
    struct stat st;
    if (stat(path, &st) != 0) return false;
    *isdir = S_ISDIR(st.st_mode);
    return true;
}
static void conf_set_str(int *, const char *key, const char *value) {
    assert(std::strncmp(key, "tug_model_", 10) == 0);
    if (value != NULL)
        saved_tugs[key] = value;
    else
        saved_tugs.erase(key);
    writes++;
}
static bool conf_get_str(int *, const char *key, const char **value) {
    const auto item = saved_tugs.find(key);
    if (item == saved_tugs.end()) return false;
    *value = item->second.c_str();
    return true;
}
static double saved_factor;
static void conf_set_d(int *, const char *, double value)
{ saved_factor = value; writes++; }
static bool preferences_reload_required, save_success, close_success;
static bool create_directory_recursive(const char *) { return false; }
static bool conf_write(int *, FILE *fp) {
    saves++;
    return save_success && std::fputs("test preferences\n", fp) >= 0;
}
static int close_preferences(FILE *fp) {
    const int result = std::fclose(fp);
    if (close_success) return result;
    errno = EIO;
    return EOF;
}
static void bp_nosewheel_status_invalidate(int) { invalidations++; }
static void bp_priv_disable() {
    assert(cache_shell_enabled);
    inited = cache_ready_value = cache_shell_enabled = false;
    force_reload_rqst = false;
    retirement_complete = true;
    retire_requests = 0;
    cache_retry_after = 0;
    pending_slave_valid = false;
    disables++;
}
static bool bp_priv_enable() {
    assert(!inited && !reload_rqst);
    enables++;
    inited = enable_success;
    cache_shell_enabled = cache_ready_value = enable_success;
    if (!enable_success) {
        interface_mode_change_rqst = legacy_magic_squares_reposition_rqst =
            reload_rqst = true;
    }
    return enable_success;
}
static int XPLMGetMyID() { return 73; }
static void XPLMDisablePlugin(int id) {
    assert(id == 73 && !inited && !reload_rqst && !interface_mode_change_rqst &&
        !legacy_magic_squares_reposition_rqst);
    sdk_enabled = false;
    sdk_disables++;
}
static void XPLMSpeakString(const char *message) {
    assert(std::strstr(message, "reload failed") != NULL);
    spoken++;
}
static void XPLMScheduleFlightLoop(void *, int, int) { schedules++; }
static void bp_sched_reload(void);

class SettingsWindow {
public:
    bool save_disabled = false;
    bool legacy_routes = true;
    bool fast_ground_handling = true;
    bool automatic_update_check = true;
    int pushback_speed_selection = 0;
    std::string tug_model;
    std::string tug_model_key;
    void SetVisible(bool visible) { assert(!visible); hides++; }
    void RefreshTugModel(void);
    void SaveConfig(void);
};
static SettingsWindow window;
static SettingsWindow *setup_window = &window;

#define fclose close_preferences
#include "reload_safety.inc"
#undef fclose

static void reset()
{
    bp_started = planner_open = pref_active = reload_rqst = false;
    preferences_reload_required = false;
    save_success = close_success = true;
    interface_mode_change_rqst = legacy_magic_squares_reposition_rqst = false;
    writes = saves = schedules = invalidations = disables = enables = 0;
    hides = repositions = 0;
    sdk_disables = spoken = 0;
    enable_success = sdk_enabled = inited = true;
    cache_shell_enabled = cache_ready_value = true;
    force_reload_rqst = false;
    retirement_complete = true;
    retire_requests = 0;
    cache_retry_after = 0;
    pending_slave_valid = false;
    window.save_disabled = false;
    window.automatic_update_check = true;
    update_setting = -1;
    update_requests = 0;
    gitHubVersion = {};
    window.pushback_speed_selection = 0;
    aircraft = "B738.acf";
    saved_tugs.clear();
    window.tug_model_key = current_tug_model_key();
    window.tug_model.clear();
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    bp_xpdir = argv[1];
    const std::vector<std::string> expected = {"Alpha.tug", "Zulu.tug"};
    assert(installed_tug_models() == expected);
    bp_plugindir = "missing";
    assert(installed_tug_models().empty());
    bp_plugindir = "plugin";
    for (unsigned mask = 0; mask < 8; mask++) {
        reset();
        bp_started = mask & 1;
        planner_open = mask & 2;
        window.save_disabled = mask & 4;
        assert(preferences_save_allowed(window.save_disabled) == (mask == 0));
        pref_active = true; /* Saving the current window is allowed when idle. */
        window.SaveConfig();
        if (mask) {
            assert(!writes && !saves && !schedules && !hides);
            assert(pref_active && !reload_rqst);
        } else {
            assert(writes == 5 && saves == 1 && !schedules && hides == 1);
            assert(!pref_active && !reload_rqst);
            assert(!invalidations && !disables && !enables);
        }
    }
    reset();
    check_for_updates_on_startup();
    assert(update_requests == 1 && getPluginUpdateStatus());
    window.automatic_update_check = false;
    save_success = false;
    window.SaveConfig();
    assert(automatic_update_check_enabled() && getPluginUpdateStatus());
    save_success = true;
    window.SaveConfig();
    assert(!automatic_update_check_enabled() && !getPluginUpdateStatus());
    assert(!schedules && update_requests == 1);
    check_for_updates_on_startup();
    assert(update_requests == 1 && !getPluginUpdateStatus());
    window.automatic_update_check = true;
    window.SaveConfig();
    assert(automatic_update_check_enabled() && !getPluginUpdateStatus());
    assert(!schedules && update_requests == 1);
    check_for_updates_on_startup();
    assert(update_requests == 2 && getPluginUpdateStatus());
    update_setting = 0;
    check_for_updates_on_startup();
    assert(update_requests == 2 && !getPluginUpdateStatus());
    reset();
    pref_active = preferences_reload_required = true;
    bp_xpdir = "blocked";
    window.SaveConfig();
    assert(!saves && pref_active && !hides && !schedules && !reload_rqst);
    bp_xpdir = argv[1];
    save_success = false;
    window.SaveConfig();
    assert(saves == 1 && pref_active && !hides && !schedules && !reload_rqst);
    save_success = true;
    close_success = false;
    window.SaveConfig();
    assert(saves == 2 && pref_active && !hides && !schedules && !reload_rqst);
    close_success = true;
    window.SaveConfig();
    assert(saves == 3 && schedules == 1 && hides == 1);
    assert(!pref_active && reload_rqst);
    bp_do_reload(0, 0, 0, NULL);
    assert(invalidations == 1 && disables == 1 && enables == 1);
    assert(!reload_rqst);
    reset();
    bp_conf_set_save_enabled(false);
    assert(window.save_disabled);
    bp_conf_set_save_enabled(true);
    assert(!window.save_disabled);
    setup_window = NULL;
    bp_conf_set_save_enabled(false);
    setup_window = &window;

    reset();
    planner_open = true;
    assert(!preferences_save_allowed(window.save_disabled));
    planner_open = false;
    assert(preferences_save_allowed(window.save_disabled));
    for (int choice = -1; choice <= 3; choice++) {
        reset();
        window.pushback_speed_selection = choice;
        window.legacy_routes = choice % 2 == 0;
        window.fast_ground_handling = !window.legacy_routes;
        window.tug_model = choice % 2 == 0 ? "AnotherTowbar.tug" : "";
        assert(!writes && !saves); /* Staging and closing without Save do not write. */
        window.SaveConfig();
        assert(saved_factor == bp_pushback_speed_choice(choice));
        assert(writes == 5 && saves == 1);
        assert(!schedules && !reload_rqst && !retire_requests);
        const char *model = bp_selected_tug_model();
        assert(window.tug_model.empty() ? model == NULL :
            model != NULL && window.tug_model == model);
    }
    reset();
    saved_tugs[current_tug_model_key()] = "Missing.tug";
    window.tug_model = "AnotherTowbar.tug";
    bp_started = true;
    window.SaveConfig();
    assert(!writes && std::strcmp(bp_selected_tug_model(), "Missing.tug") == 0);
    bp_started = false;
    saved_tugs[current_tug_model_key()].clear();
    assert(bp_selected_tug_model() == NULL);
    bp_conf = NULL;
    assert(bp_selected_tug_model() == NULL);
    bp_conf = &configuration;

    // The old global choice cannot identify an aircraft. It must not be used.
    reset();
    saved_tugs["tug_model"] = "TEVY-Towbar.tug";
    assert(bp_selected_tug_model() == NULL);
    assert(current_tug_model_key() == "tug_model_B738_acf");
    window.tug_model = "TEVY-Towbar.tug";
    window.SaveConfig();
    assert(std::strcmp(bp_selected_tug_model(), "TEVY-Towbar.tug") == 0);
    assert(saved_tugs["tug_model"] == "TEVY-Towbar.tug");
    aircraft = "B777-300 ER.acf";
    assert(current_tug_model_key() == "tug_model_B777-300_ER_acf");
    assert(bp_selected_tug_model() == NULL);

    // A window left open during an aircraft change must not write stale edits.
    window.tug_model = "StaleSelection.tug";
    unsigned old_writes = writes;
    window.SaveConfig();
    assert(writes == old_writes + 4 && bp_selected_tug_model() == NULL);
    window.RefreshTugModel();
    assert(window.tug_model.empty());
    window.tug_model = "Alpha.tug";
    window.RefreshTugModel(); // No change of aircraft: preserve unsaved edit.
    assert(window.tug_model == "Alpha.tug" && bp_selected_tug_model() == NULL);
    window.SaveConfig();
    assert(std::strcmp(bp_selected_tug_model(), "Alpha.tug") == 0);
    SettingsWindow reopened;
    reopened.RefreshTugModel();
    assert(reopened.tug_model == "Alpha.tug");

    aircraft = "B738.acf";
    window.RefreshTugModel();
    assert(window.tug_model == "TEVY-Towbar.tug");
    window.tug_model.clear();
    window.SaveConfig();
    assert(bp_selected_tug_model() == NULL);
    aircraft = "B777-300 ER.acf";
    window.RefreshTugModel();
    assert(window.tug_model == "Alpha.tug");
    assert(std::strcmp(bp_selected_tug_model(), "Alpha.tug") == 0);
    aircraft.clear();
    window.RefreshTugModel();
    assert(current_tug_model_key().empty() && window.tug_model.empty());
    assert(bp_selected_tug_model() == NULL);
    old_writes = writes;
    window.SaveConfig();
    assert(writes == old_writes + 4);
    assert(saved_tugs.size() == 2 && saved_tugs["tug_model"] == "TEVY-Towbar.tug");

    for (unsigned mask = 1; mask < 4; mask++) {
        reset();
        bp_started = mask & 1;
        planner_open = mask & 2;
        bp_sched_reload();
        assert(!schedules && !reload_rqst);
    }
    for (unsigned mask = 1; mask < 8; mask++) {
        reset();
        bp_sched_reload();
        assert(reload_rqst && schedules == 1);
        bp_started = mask & 1;
        planner_open = mask & 2;
        pref_active = mask & 4;
        bp_do_reload(0, 0, 0, NULL);
        assert(!reload_rqst && !invalidations && !disables && !enables);
        bp_started = planner_open = pref_active = false;
        bp_do_reload(0, 0, 0, NULL);
        assert(!invalidations && !disables && !enables);
        bp_sched_reload();
        bp_do_reload(0, 0, 0, NULL);
        assert(invalidations == 1 && disables == 1 && enables == 1);
    }
    reset();
    inited = cache_ready_value = false;
    retirement_complete = false;
    pending_slave_valid = true;
    cache_retry_after = 12;
    force_reload_rqst = true;
    bp_sched_reload();
    assert(reload_rqst && retire_requests == 1 && !pending_slave_valid &&
        !cache_retry_after);
    assert(bp_do_reload(0, 0, 0, NULL) == -1 && reload_rqst && !disables);
    retirement_complete = true;
    assert(!bp_do_reload(0, 0, 0, NULL) && !reload_rqst &&
        disables == 1 && enables == 1 && force_reload_rqst);
    reset();
    enable_success = false;
    bp_sched_reload();
    bp_do_reload(0, 0, 0, NULL);
    assert(disables == 1 && enables == 1 && sdk_disables == 1 && spoken == 1);
    assert(!sdk_enabled && !inited && !reload_rqst);
    bp_do_reload(0, 0, 0, NULL);
    assert(disables == 1 && enables == 1 && !repositions);
    enable_success = true;
    assert(bp_priv_enable());
    sdk_enabled = true;
    assert(inited && enables == 2);
    puts("Preferences save/reload safety: all cases passed");
}
