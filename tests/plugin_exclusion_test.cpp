#include "plugin_exclusion.h"
#include <cassert>
#include <cstdlib>
#include <cstring>

using XPLMPluginID = int;
using bool_t = bool;
#define B_FALSE false
#define B_TRUE true
#define _(text) text
static void logMsg(const char *, ...) {}
#define BP_PLUGIN_SIG "skiselkov.BetterPushback"
#define safe_calloc calloc

static const char *saved, *saved_acf;
static int bp_conf, lookups, disables, enables;
static struct {
    const char *signature, *path;
    bool enabled;
} plugins[] = {
    {"org.vatsim.xpilot", "Resources/plugins/xPilot", true},
    {"ORG.VATSIM.XPILOT", "Aircraft/test/plugins/xPilot", true},
    {"org.vatsim.xpilot.helper", "Resources/plugins/tracker", true},
    {"aircraft.test", "Aircraft/test/plugins/acf", true},
    {"pluginadmin", "Resources/plugins/admin", true}
};

static bool conf_get_str(int, const char *key, const char **value) {
    assert(!strcmp(key, "plg_to_exclude"));
    *value = saved;
    return saved != nullptr;
}

static bool conf_get_str_per_acf(char *key, char **value) {
    assert(!strcmp(key, "plg_acf_to_exclude"));
    *value = const_cast<char *>(saved_acf);
    return saved_acf != nullptr;
}

static int XPLMCountPlugins() { return sizeof(plugins) / sizeof(plugins[0]); }
static int XPLMGetNthPlugin(int i) { return i; }
static void XPLMGetPluginInfo(int i, char *name, char *path, char *signature, char *) {
    strcpy(name, "Versioned display name");
    strcpy(path, plugins[i].path);
    strcpy(signature, plugins[i].signature);
}
static int XPLMFindPluginBySignature(const char *signature) {
    ++lookups;
    for (int i = 0; i < XPLMCountPlugins(); ++i)
        if (!strcmp(signature, plugins[i].signature))
            return i;
    return -1;
}
static bool XPLMIsPluginEnabled(int i) { return plugins[i].enabled; }
static void XPLMDisablePlugin(int i) {
    assert(i != 0 && i != 1);
    ++disables;
    plugins[i].enabled = false;
}
static int XPLMEnablePlugin(int i) {
    assert(i != 0 && i != 1);
    ++enables;
    plugins[i].enabled = true;
    return 1;
}

#include "exclusion.inc"

static void check_list(comboList_t &list, int expected, int other) {
    assert(list.list_size == 2 && list.selected == expected);
    assert(!strcmp(list.combo_list[0].value, "None"));
    assert(!strcmp(list.combo_list[1].value, plugins[other].signature));
    for (int i = 0; i < list.list_size; ++i) {
        free(const_cast<char *>(list.combo_list[i].string));
        free(const_cast<char *>(list.combo_list[i].value));
    }
    free(list.combo_list);
}

int main() {
    assert(!bp_plugin_exclusion_protected(nullptr));
    assert(!bp_plugin_exclusion_protected("org.vatsim.x"));
    assert(!bp_plugin_exclusion_protected("org.vatsim.xpilot.helper"));
    SettingsWindow settings;
    for (int i = 0; i < 2; ++i) {
        saved = saved_acf = plugins[i].signature;
        plugins[i].enabled = i == 0;
        // Simulate old settings before the Preferences window has ever opened.
        eye_track_debut();
        eye_track_fini();
        acf_plg_debut();
        acf_plg_debut();
        acf_plg_fini();
        assert(!lookups && !disables && !enables);
        assert(plugins[i].enabled == (i == 0));
        assert(eye_tracker_plg.plg_id == -1 && acf_tracker_plg_exclude.plg_id == -1);
        assert(!acf_tracker_plg_exclude.exclusion_started);
        settings.load();
        check_list(plg_list, 0, 2);
        check_list(plg_acf_list, 0, 3);
    }
    saved = plugins[2].signature;
    saved_acf = plugins[3].signature;
    settings.load();
    check_list(plg_list, 1, 2);
    check_list(plg_acf_list, 1, 3);
    eye_track_debut();
    acf_plg_debut();
    acf_plg_debut();
    assert(!plugins[2].enabled && !plugins[3].enabled && disables == 2);
    eye_track_fini();
    acf_plg_fini();
    assert(plugins[2].enabled && plugins[3].enabled && enables == 2 && lookups == 2);
    saved = saved_acf = nullptr;
    eye_track_debut();
    eye_track_fini();
    acf_plg_debut();
    acf_plg_fini();
    assert(lookups == 2 && disables == 2 && enables == 2);
}
