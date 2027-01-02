/*
 * CDDL HEADER START
 *
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the CDDL is also available via the Internet at
 * http://www.illumos.org/license/CDDL.
 *
 * CDDL HEADER END
 */
/*
 * Copyright 2022 Saso Kiselkov. All rights reserved.
 * Copyright 2024 Robert Wellinger. All rights reserved.
 */

#include <curl/curl.h>
#include <errno.h>
#include <string.h>

#include <XPLMDataAccess.h>
#include <XPLMGraphics.h>
#include <XPLMPlanes.h>
#include <XPLMPlugin.h>
#include <XPLMProcessing.h>
#include <XPStandardWidgets.h>
#include <XPWidgets.h>

#include <acfutils/assert.h>
#include <acfutils/dr.h>
#include <acfutils/intl.h>
#include <ctype.h>
#include <stdlib.h>

#include "bp.h"
#include "cfg.h"
#include "ground_ops_ui.h"
#include "msg.h"
#include "ui_click_sound.h"
#include "ui_runtime.h"
#include "user_guide_window.h"
#include "xplane.h"

#include "xp_img_window.h"
#include "contrib/ImgWindowChrome.h"
#include "contrib/ImgWindowPrefs.h"

#include <memory>
#include <string>

#define GITURL                                                                 \
  "https://api.github.com/repos/olivierbutler/BetterPusbackMod/releases/"      \
  "latest"

#define DL_TIMEOUT 5L /* seconds */
#define MAX_VERSION_BF_SIZE 32000

#define CONF_FILENAME "BetterPushback.cfg"
#define CONF_DIRS bp_xpdir, "Output", "preferences"
#define MISC_FILENAME "Miscellaneous.prf"
#define XP_PREF_WINDOWS "X-Plane Window Positions.prf"
conf_t *bp_conf = NULL;

static bool_t inited = B_FALSE;
bool_t setup_view_callback_is_alive = B_FALSE;

#define MAIN_WINDOW_W 840
#define MAIN_WINDOW_H 508

#define ROUNDED 8.0f
#define TOOLTIP_BG_COLOR ImVec4(0.2f, 0.3f, 0.8f, 1.0f)
#define LINE_THICKNESS 1.0f
#define BUTTON_DISABLED 0.5f

#define MONITOR_AUTO -1

#define COPYRIGHT_TITLE "BetterPushback " BP_PLUGIN_VERSION
#define COPYRIGHT1                                                             \
  "© 2017-" COPYRIGHT_YEAR                                                     \
  " S.Kiselkov, Robwell, O.Butler, Ezsimulations, Wahltho. All rights reserved."
#define COPYRIGHT2                                                             \
  "BetterPushback is open-source software. See COPYING for more information."

/* Warning this is used on PO Translation as ID */
#define TOOLTIP_HINT                                                           \
  "Hint: hover the mouse cursor over any button or option to see what it does."

static fov_t fov_values = {0};
static struct {
  dr_t fov_h_deg;
  dr_t fov_h_ratio;
  dr_t fov_roll;
  dr_t fov_v_deg;
  dr_t fov_v_ratio;
  dr_t ui_scale;
} drs;

static struct {
  bool_t new_version_available;
  char version[MAX_VERSION_BF_SIZE];
} gitHubVersion;

struct curl_memory {
  char *response;
  size_t size;
};

monitors_t monitor_def = {0};
// by default we have only 1 monitor with org (0,0)
// later we will set it with the first monitor found or
// with the one selected in the preferences

void get_fov_values_impl(fov_t *values);

void set_fov_values_impl(fov_t *values);

void fetchGitVersion(void);

const char *ground_crew_audio_volume_tooltip =
    "### Ground Crew Audio Volume\n"
    "Relative playback volume for ground crew radio callouts (also adjustable via dataref `bp/ground_crew_audio_volume`).\n\n"
    "<small>_Release or scroll the slider to hear a live ground-crew voice preview._</small>";

const char *ground_ops_ui_size_tooltip =
    "Scales the complete Ground Operations interface, including text, "
    "controls, spacing and hit targets.";
const char *ground_ops_auto_expand_tooltip =
    "Expand the compact Ground Operations panel for required pilot actions, "
    "then collapse it shortly after the action is completed.";

const char *pushback_interface_tooltip =
    "Select one global pushback interface. Ground Operations uses the newer "
    "floating panel; Magic Squares uses the classic screen-edge action buttons. "
    "The selection applies immediately while idle. Save preferences to keep "
    "it for the next simulator start.";

const char *magic_squares_height_tooltip =
    "Slide this bar to move the magic squares up or down.";

const char *display_marshaller_tooltip =
    "Show the marshaller during normal pushback operations. Emergency Tow "
    "never displays the marshaller.";

const char *crew_language_tooltip =
    "My language only at domestic airports:\n"
    "Ground crew speaks my language only if the country the airport is "
    "in speaks my language. Otherwise the ground crew speaks English "
    "with a local accent.\n\n"
    "My language at all airports:\n"
    "Ground crew speaks my language irrespective "
    "of what country the airport is in.\n\n"
    "English at all airports:\n"
    "Ground crew always speaks English "
    "with a local accent.";

const char *dev_menu_tooltip = "Show the developer menu options.";
const char *save_prefs_tooltip = "Save current preferences to disk.";
const char *legacy_routes_tooltip =
    "Automatically recall and save routes using the original position and "
    "heading cache, without gate-slot selection or replacement dialogs. "
    "The newer saved gate slots remain unchanged.";
const char *fast_ground_handling_tooltip =
    "Skip artificial ground handling waits and animations, including "
    "disconnect after parking brake set. Does not change towing speed; "
    "use Pushback speed separately. Brake checks remain unchanged.";
const char *pushback_speed_tooltip =
    "Speeds up automatic pushback and towing, including turns, acceleration "
    "and deceleration. Does not change simulator speed, manual towing, "
    "ground handling or parking-brake checks. "
    "Saved changes apply to the next operation.";
const char *disco_when_done_tooltip =
    "Never ask and always automatically disconnect "
    "the tug when the pushback operation is complete.";
const char *per_aircraft_is_global_tooltip =
    "When enabled, all per aircraft settings becomes global.";
const char *always_connect_tug_first_tooltip =
    "The push process is always halted when the tug is at the nose of the "
    "aircraft.\n"
    "The process will proceed by triggering again the 'start pushback' "
    "command.";
const char *tug_starts_next_plane_tooltip =
    "The tug appears next to the plane avoiding in certain case that he is "
    "travelling inside the buildings.";
const char *tug_auto_start_tooltip =
    "The tug will appear once the beacon light is switched from off to on "
    "then the process will proceed as 'connect the tug first'.";
const char *ignore_park_brake_tooltip =
    "### Skip Parking Brake Check\n"
    "Skip the **\"set parking brake\"** check at the beginning and/or end of pushback.\n\n"
    "Some aircraft can become stuck on this check at the beginning and/or end of the operation. "
    "Enabling this helps with aircraft that exhibit this issue (such as the King Air 350).";
const char *hide_xp11_tug_tooltip =
    "Hides default X-Plane 11 pushback tug.\n"
    "Restart X-Plane for this change to take effect.";
const char *hide_magic_squares_tooltip =
    "Hides the Magic Squares shortcut buttons on the left side of the screen (the first button opens the planner and the second starts pushback).";
const char *doors_check_tooltip =
    "### Doors / GPU / ASU Check\n"
    "Choose what happens if doors are open or a GPU/ASU is still connected before pushback:\n\n"
    "<!-- table: borderless noheader cols=\"116,244\" -->\n"
    "| Mode | Behavior |\n"
    "|---:|:---|\n"
    "| <badge=#2e7d32>Active + voice</badge> | Ground crew notifies you and waits until all doors/GPU/ASU are cleared. |\n"
    "| <badge=#b86e00>Active (silent)</badge> | Ground crew waits silently until all doors/GPU/ASU are cleared. |\n"
    "| <badge=#607d8b>Ignore</badge> | Skip the check and begin pushback immediately. |";

const char *monitor_tooltip =
    "In a multi-monitor setup, BetterPushback uses the primary monitor (the one showing the X-Plane menu bar) and selects it automatically. "
    "If automatic detection picks the wrong display, choose the monitor that works here (monitor numbers are arbitrary).";

const char *eye_tracker_tooltip =
    "### Eye Tracker Plugin Exclusion\n"
    "Some eye-tracker plugins take over X-Plane's camera system and interfere with BetterPushback while using the route planner or tug view. "
    "If affected, select the conflicting plugin here to temporarily disable it during planner/tug views.\n\n"
    "<badge=#c62828>CAUTION</badge> Only change this if you know a specific plugin conflicts -- disabling the wrong plugin may cause X-Plane to crash. Leave set to **None** otherwise.";

const char *plugin_acf_tooltip =
    "### Aircraft Plugin Exclusion\n"
    "Some aircraft-bundled plugins can conflict with BetterPushback during pushback operations. "
    "If affected, select the conflicting aircraft plugin here to temporarily disable it during pushback.\n\n"
    "<badge=#c62828>CAUTION</badge> Only change this if you know a specific plugin conflicts -- disabling the wrong plugin may cause X-Plane to crash. Leave set to **None** otherwise.";

typedef struct {
  const char *string;
  bool use_chinese;
  const char *value;
} comboList_t_;

typedef struct {
  comboList_t_ *combo_list;
  int list_size;
  const char *name;
  int selected;
} comboList_t;

comboList_t_ language_list_[] = {{_("X-Plane's language"), B_FALSE, "xp_l"},
                                 {"Deutsch", B_FALSE, "de"},
                                 {"English", B_FALSE, "en"},
                                 {"Español", B_FALSE, "es"},
                                 {"Italiano", B_FALSE, "it"},
                                 {"Français", B_FALSE, "fr"},
                                 {"Português", B_FALSE, "pt"},
                                 {"Português do Brasil", B_FALSE, "pt_BR"},
                                 {"Русский", B_FALSE, "ru"},
                                 {"繁體中文", B_TRUE, "zh"},
                                 {"简体中文", B_TRUE, "zh_CN"}};

comboList_t language_list = {language_list_, IM_ARRAYSIZE(language_list_),
                             "##lang_list", 0};

comboList_t_ ground_ops_ui_size_list_[] = {{"Standard", B_FALSE, "0"},
                                           {"Large", B_FALSE, "1"},
                                           {"Extra large", B_FALSE, "2"}};

comboList_t ground_ops_ui_size_list = {
    ground_ops_ui_size_list_, IM_ARRAYSIZE(ground_ops_ui_size_list_),
    "##ground_ops_ui_size", GROUND_OPS_UI_SIZE_STANDARD};

comboList_t_ pushback_interface_list_[] = {
    {"Ground Operations", B_FALSE, "0"},
    {"Legacy magic squares", B_FALSE, "1"}};

comboList_t pushback_interface_list = {
    pushback_interface_list_, IM_ARRAYSIZE(pushback_interface_list_),
    "##pushback_interface", BP_INTERFACE_MODE_GROUND_OPS};

comboList_t_ crew_lang_list_[] = {
    {"My language only at domestic airports", B_FALSE, "0"},
    {"My language at all airports", B_FALSE, "1"},
    {"English at all airports", B_FALSE, "2"}};

comboList_t crew_lang_list = {crew_lang_list_, IM_ARRAYSIZE(crew_lang_list_),
                              "##crew_lang_list", 0};

#define MAX_MONITOR_COUNT 7
comboList_t_ monitor_list_[MAX_MONITOR_COUNT] = {
    {"Automatic", B_FALSE, "0"},  {"Monitor #0", B_FALSE, "1"},
    {"Monitor #1", B_FALSE, "1"}, {"Monitor #2", B_FALSE, "1"},
    {"Monitor #3", B_FALSE, "1"}, {"Monitor #4", B_FALSE, "1"},
    {"Monitor #5", B_FALSE, "2"}};

comboList_t monitor_list = {monitor_list_, 0, "##monitor_list", 0};

comboList_t_ *radio_device_list_ = nullptr;
comboList_t radio_device_list = {radio_device_list_, 0, "##radio_device_list",
                                 0};

comboList_t_ *sound_device_list_ = nullptr;
comboList_t sound_device_list = {sound_device_list_, 0, "##sound_device_list",
                                 0};

comboList_t_ *plg_list_ = nullptr;
comboList_t plg_list = {plg_list_, 0, "##plg_list", 0};

comboList_t_ *plg_list_acf_ = nullptr;
comboList_t plg_acf_list = {plg_list_acf_, 0, "##plg_acf_list", 0};

comboList_t_ *doors_check_list_ = nullptr;
comboList_t doors_check_list = {doors_check_list_, 0, "##doors_check", 0};

comboList_t_ *hide_magic_squares_global_list_ = nullptr;
comboList_t hide_magic_squares_global_list = {hide_magic_squares_global_list_,
                                              0, "##hide_magic_global", 0};

static bool_t preferences_save_allowed(bool_t disabled) {
  return !disabled && !bp_started && !planner_open;
}

static std::unique_ptr<ImgWindowPrefs> g_bp_ui_prefs;

ImgWindowPrefs &bp_ui_prefs() {
  if (!g_bp_ui_prefs) {
    char *path = mkpathname(CONF_DIRS, "BetterPushback-ui.prf", NULL);
    std::string prefsPath = (path != nullptr && path[0] != '\0')
                                ? std::string(path)
                                : std::string("Output/preferences/BetterPushback-ui.prf");
    free(path);
    g_bp_ui_prefs = std::make_unique<ImgWindowPrefs>(std::move(prefsPath), true);
  }
  return *g_bp_ui_prefs;
}

void bp_ui_prefs_save_if_dirty() {
  if (g_bp_ui_prefs) {
    (void)g_bp_ui_prefs->SaveIfDirty();
  }
}

static void bp_ui_prefs_fini() {
  if (g_bp_ui_prefs) {
    (void)g_bp_ui_prefs->SaveIfDirty();
    g_bp_ui_prefs.reset();
  }
}

static ImGui::WindowChromeState &prefs_chrome_state() {
  static ImGui::WindowChromeState s_state;
  static bool s_inited = false;
  if (!s_inited) {
    s_state.theme_index = ImGui::WindowChromeTheme_Charcoal;
    s_state.glass_on = true;
    s_state.glass_opacity = 0.92f;
    s_state.opaque_saturation = 1.00f;
    s_state.dynamic_cursors = true;
    s_inited = true;
  }
  return s_state;
}

class SettingsWindow : public XPImgWindow {
public:
  SettingsWindow(WndMode _mode = WND_MODE_FLOAT_CENTERED);
  void CenterText(const char *text);
  bool CenterButton(const char *text);
  void Tooltip(const char *tip);
  void LabelWithTooltip(const char *label, const char *tip);
  bool_t CheckboxWithTooltip(const char *id, bool_t *val, const char *tip);
  bool_t ToggleWithTooltip(const char *label_id, bool_t *val, const char *tip);
  void drawInterfaceModeToggle(const char *id);
  bool_t comboList(comboList_t *list, const char *tip = nullptr,
                   const char *const *item_tips = nullptr);
  std::string ExportStateString() const {
    return ImgWindowChrome::ExportStateString(*this, prefs_chrome_state());
  }
  bool ImportStateString(const char *str) {
    return ImgWindowChrome::ImportStateString(*this, prefs_chrome_state(), str);
  }
  bool_t save_disabled;

  ~SettingsWindow() {
    msg_preview_fini();
    bp_ui_prefs_save_if_dirty();
    if (g_bp_ui_prefs) {
      g_bp_ui_prefs->Unbind("prefs_window");
    }
    comboList_free(&radio_device_list);
    comboList_free(&sound_device_list);
    comboList_free(&plg_list);
    comboList_free(&plg_acf_list);
    comboList_free(&doors_check_list);
    comboList_free(&hide_magic_squares_global_list);
  }

  bool_t getIsDestroy(void) { return is_destroy; }

private:
  ImGui::WindowChromeConfig mChromeConfig;
  bool mChromeThemeApplied = false;
  const char *lang;
  bool_t is_chinese;
  lang_pref_t lang_pref;
  bool_t disco_when_done;
  bool_t display_marshaller;
  bool_t auto_expand_actions;
  bool_t ignore_park_brake;
  bool_t hide_magic_squares;
  bool_t dont_hide;
  bool_t always_connect_tug_first;
  bool_t legacy_routes;
  bool_t fast_ground_handling;
  int pushback_speed_selection;
  bool_t per_aircraft_is_global;
  bool_t xp11_only;
  bool_t is_destroy;
  bool_t tug_starts_next_plane;
  bool_t tug_auto_start;
  int pushback_interface_mode;
  int ground_ops_ui_size;
  int magic_squares_height;
  int monitor_id;
  int for_credit;
  int doors_check;
  int hide_magic_squares_global;
  int mPendingTab = -1;
  bool mLastVrEnabled = false;
  float mCrewVolPreviewAt = -1.0f;
  float mImGeeBadgeW = 0.0f;
  float mImGeeBadgeH = 0.0f;
  const char *radio_dev, *sound_dev, *plg_to_exclude, *plg_acf_to_exclude;
  void LoadConfig(void);
  void SaveConfig(void);
  void sound_comboList_init(comboList_t *list);
  void plugin_comboList_init(comboList_t *list, bool_t only_aircraft);
  void doorscheck_comboList_init(comboList_t *list);
  void hide_magic_squares_global_comboList_init(comboList_t *list);
  void comboList_free(comboList_t *list);
  void initPerAircraftSettings(void);
  void buildPreferencesContent();

protected:
  ImGuiWindowFlags_ beforeBegin() override;
  void buildInterface() override;
};

SettingsWindow::SettingsWindow(WndMode _mode)
    : XPImgWindow((_mode == WND_MODE_FLOAT_CENTERED && bp_ui_prefs().HasKey("prefs_window"))
                      ? WND_MODE_FLOAT_OR_VR
                      : ((_mode == WND_MODE_FLOAT_CENTERED) ? WND_MODE_FLOAT_CNT_VR : _mode),
                  WND_STYLE_CHROME,
                  WndRect(0, MAIN_WINDOW_H, MAIN_WINDOW_W, 0)),
      is_destroy(B_FALSE), for_credit(0), save_disabled(bp_started) {
  mLastVrEnabled = IsVREnabled();
  SetWindowTitle(_("BetterPushback Preferences"));
  SetWindowResizingLimits(760, 360, 2400, 1800);
  mChromeConfig.title = _("BetterPushback Preferences");
  mChromeConfig.tier = ImGui::WindowChromeTier::Panel;
  mChromeConfig.width_policy = ImGui::WindowChromeWidthPolicy::MinWidthLock;
  mChromeConfig.enable_row1 = true;
  mChromeConfig.enable_close_button = true;
  mChromeConfig.enable_popout_button = true;
  mChromeConfig.enable_zoom = true;
  mChromeConfig.zoom_commit_delay_sec = 0.50f;
  mChromeConfig.enable_fit = true;
  mChromeConfig.enable_theme = true;
  mChromeConfig.enable_glass = true;
  mChromeConfig.enable_opacity = true;
  mChromeConfig.enable_cursor_toggle = true;
  SetBaselineMinContentSize(776, 476, 2400, 1800);
  const bool loaded = bp_ui_prefs().Bind("prefs_window", *this);
  ImGui::WindowChromeState &chrome = prefs_chrome_state();
  mChromeThemeApplied = false;
  SetImgCursorHandling(chrome.dynamic_cursors);
  SetCurrentZoomScale(chrome.GetZoom());
  if (!loaded && std::fabs(chrome.GetZoom() - 1.0f) > 0.0005f) {
    ScaleWindowGeometry(1.0f, chrome.GetZoom());
  }
  LoadConfig();
  setup_view_callback_is_alive = B_TRUE;
}

void SettingsWindow::initPerAircraftSettings(void) {
  disco_when_done = B_FALSE;
  (void)conf_get_b_per_acf((char *)"disco_when_done", &disco_when_done);

  ignore_park_brake = B_FALSE;
  (void)conf_get_b_per_acf((char *)"ignore_park_brake", &ignore_park_brake);

  doors_check = DOOR_CHECK_ActiveWithMessage;
  (void)conf_get_i_per_acf((char *)"doors_check", &doors_check);

  hide_magic_squares = B_FALSE;
  (void)conf_get_b_per_acf((char *)"hide_magic_squares", &hide_magic_squares);

  magic_squares_height = 50;
  (void)conf_get_i_per_acf((char *)"magic_squares_height",
                           &magic_squares_height);
  magic_squares_height = MAX(20, MIN(80, magic_squares_height));
}
void SettingsWindow::LoadConfig(void) {

  lang = NULL;
  language_list.selected = 0;
  is_chinese = B_FALSE;

  if (conf_get_str(bp_conf, "lang", &lang)) {
    for (int i = 0; i < language_list.list_size; i++) {
      if ((strcmp(lang, language_list.combo_list[i].value) == 0)) {
        language_list.selected = i;
        break;
      }
    }
    is_chinese = (strncmp(lang, "zh", 2) == 0);
  }

  lang_pref = LANG_PREF_MATCH_REAL;
  conf_get_i(bp_conf, "lang_pref", (int *)&lang_pref);
  crew_lang_list.selected = lang_pref;

  pushback_interface_mode = bp_get_interface_mode();
  pushback_interface_list.selected = pushback_interface_mode;

  ground_ops_ui_size = GROUND_OPS_UI_SIZE_STANDARD;
  (void)conf_get_i(bp_conf, "ground_ops_ui_size", &ground_ops_ui_size);
  if (!ground_ops_ui_size_valid(ground_ops_ui_size))
    ground_ops_ui_size = GROUND_OPS_UI_SIZE_STANDARD;
  ground_ops_ui_size_list.selected = ground_ops_ui_size;

  auto_expand_actions = B_FALSE;
  (void)conf_get_b(bp_conf, "ground_ops_auto_expand_actions",
                   &auto_expand_actions);

  display_marshaller = B_TRUE;
  (void)conf_get_b(bp_conf, "display_marshaller", &display_marshaller);

  initPerAircraftSettings();

  per_aircraft_is_global = B_FALSE;
  (void)conf_get_b(bp_conf, "per_aircraft_is_global", &per_aircraft_is_global);

  xp11_only = (bp_xp_ver >= 11000 && bp_xp_ver < 12000);
  dont_hide = B_FALSE;
  (void)conf_get_b(bp_conf, "dont_hide_xp11_tug", &dont_hide);

  always_connect_tug_first = B_FALSE;
  (void)conf_get_b(bp_conf, "always_connect_tug_first",
                   &always_connect_tug_first);

  legacy_routes = bp_legacy_routes();
  fast_ground_handling = bp_fast_ground_handling();
  const double speed_factor = bp_pushback_speed_factor();
  pushback_speed_selection =
      (speed_factor == 2.0 ? 2 : (speed_factor == 1.5 ? 1 : 0));

  tug_starts_next_plane = B_FALSE;
  (void)conf_get_b(bp_conf, "tug_starts_next_plane", &tug_starts_next_plane);

  // feature disabled for now
  //  tug_auto_start = B_FALSE;
  //  (void)conf_get_b(bp_conf, "tug_auto_start", &tug_auto_start);

  initMonitorOrigin();

  monitor_list.list_size =
      monitor_def.monitor_count <= 1 ? 0 : monitor_def.monitor_count + 1;
  monitor_list.selected = 0;
  monitor_id = MONITOR_AUTO;
  (void)conf_get_i(bp_conf, "monitor_id", &monitor_id);
  if (monitor_id > MONITOR_AUTO) {
    monitor_list.selected = monitor_id + 1;
  }
  if (monitor_list.selected > MAX_MONITOR_COUNT) {
    monitor_list.selected = 0;
  }

  radio_dev = NULL;
  sound_comboList_init(&radio_device_list);
  radio_device_list.selected = 0;
  if (conf_get_str(bp_conf, "radio_device", &radio_dev)) {
    for (int i = 0; i < radio_device_list.list_size; i++) {
      if ((strcmp(radio_dev, radio_device_list.combo_list[i].value) == 0)) {
        radio_device_list.selected = i;
        break;
      }
    }
  }

  sound_dev = NULL;
  sound_comboList_init(&sound_device_list);
  sound_device_list.selected = 0;
  if (conf_get_str(bp_conf, "sound_device", &sound_dev)) {
    for (int i = 0; i < sound_device_list.list_size; i++) {
      if ((strcmp(sound_dev, sound_device_list.combo_list[i].value) == 0)) {
        sound_device_list.selected = i;
        break;
      }
    }
  }

  plg_to_exclude = NULL;
  plugin_comboList_init(&plg_list, B_FALSE);
  plg_list.selected = 0;
  if (conf_get_str(bp_conf, "plg_to_exclude", &plg_to_exclude)) {
    for (int i = 0; i < plg_list.list_size; i++) {
      if ((strcmp(plg_to_exclude, plg_list.combo_list[i].value) == 0)) {
        plg_list.selected = i;
        break;
      }
    }
  }

  plg_acf_to_exclude = NULL;
  plugin_comboList_init(&plg_acf_list, B_TRUE);
  plg_acf_list.selected = 0;
  if (conf_get_str_per_acf((char *)"plg_acf_to_exclude",
                           (char **)&plg_acf_to_exclude)) {
    for (int i = 0; i < plg_acf_list.list_size; i++) {
      if (strcmp(plg_acf_to_exclude, plg_acf_list.combo_list[i].value) == 0) {
        plg_acf_list.selected = i;
        break;
      }
    }
  }

  doorscheck_comboList_init(&doors_check_list);
  doors_check_list.selected = doors_check;

  hide_magic_squares_global_comboList_init(&hide_magic_squares_global_list);
  hide_magic_squares_global = HIDE_M_SQUARE_USE_ACF_SETTING;
  (void)conf_get_i(bp_conf, "hide_magic_squares_global",
                   &hide_magic_squares_global);
  hide_magic_squares_global_list.selected = hide_magic_squares_global;
}

void SettingsWindow::plugin_comboList_init(comboList_t *list,
                                           bool_t only_aircraft) {
  int num_plg = XPLMCountPlugins();
  XPLMPluginID plg_id;
  char plg_name[256] = {0};
  char plg_signature[256] = {0};
  char path[1024] = {0};
  int num_resource_plg = 1;
  const char *search_path = "Resources/plugins/";

  if (only_aircraft) {
    search_path = "Aircraft/";
  }

  list->combo_list =
      (comboList_t_ *)safe_calloc(num_plg + 1, sizeof(comboList_t_));
  list->list_size = num_plg + 1;
  list->combo_list[0].string = strdup(_("None"));
  list->combo_list[0].use_chinese = B_FALSE;
  list->combo_list[0].value = strdup(list->combo_list[0].string);

  for (int i = 0; i < num_plg; i++) {
    plg_id = XPLMGetNthPlugin(i);
    XPLMGetPluginInfo(plg_id, plg_name, path, plg_signature, NULL);
    // excluding pluginadmin and Navigraph and BpB !!!!!
    if ((strstr(plg_signature, "pluginadmin") != NULL) ||
        (strstr(plg_signature, BP_PLUGIN_SIG) != NULL) ||
        (strstr(plg_signature, "skiselkov.xraas2") != NULL) ||
        (strstr(plg_signature, "Navigraph") != NULL)) {
      continue;
    }
    if (strstr(path, search_path) != NULL) {
      list->combo_list[num_resource_plg].string = strdup(plg_name);
      list->combo_list[num_resource_plg].use_chinese = B_FALSE;
      list->combo_list[num_resource_plg].value = strdup(plg_signature);
      num_resource_plg++;
    }
  }
  list->list_size = num_resource_plg;
}

void SettingsWindow::sound_comboList_init(comboList_t *list) {
  size_t num_devs;
  char **devs = openal_list_output_devs(&num_devs);

  list->combo_list =
      (comboList_t_ *)safe_calloc(num_devs + 1, sizeof(comboList_t_));
  list->list_size = num_devs + 1;
  list->combo_list[0].string = strdup(_("Default output device"));
  list->combo_list[0].use_chinese = B_FALSE;
  list->combo_list[0].value = strdup(list->combo_list[0].string);

  for (size_t i = 1; i < (num_devs + 1); i++) {
    list->combo_list[i].string = strdup(devs[i - 1]);
    list->combo_list[i].use_chinese = B_FALSE;
    list->combo_list[i].value = strdup(list->combo_list[i].string);
  }
}

void SettingsWindow::doorscheck_comboList_init(comboList_t *list) {
  // Options for doors/GPU/ASU check
  list->combo_list = (comboList_t_ *)safe_calloc(3, sizeof(comboList_t_));
  list->list_size = 3;

  // These should follow the order of the DoorCheck enum
  static const char *doors_check_strings[] = {
      "Active with ground crew message", "Active, but stay silent", "Ignore"};

  for (int i = 0; i < 3; ++i) {
    list->combo_list[i].string = strdup(doors_check_strings[i]);
    list->combo_list[i].use_chinese = B_FALSE;
    list->combo_list[i].value = strdup("");
  }
}

void SettingsWindow::hide_magic_squares_global_comboList_init(
    comboList_t *list) {
  list->combo_list = (comboList_t_ *)safe_calloc(3, sizeof(comboList_t_));
  list->list_size = 3;

  // These should follow the order of the DoorCheck enum
  static const char *hide_square_strings[] = {_("Use Aircraft setting"),
                                              _("Yes"), _("No")};

  for (int i = 0; i < 3; ++i) {
    list->combo_list[i].string = strdup(hide_square_strings[i]);
    list->combo_list[i].use_chinese = B_FALSE;
    list->combo_list[i].value = strdup("");
  }
}

void SettingsWindow::comboList_free(comboList_t *list) {
  for (size_t i = 0; i < list->list_size; i++) {
    free((void *)list->combo_list[i].string);
    free((void *)list->combo_list[i].value);
  }
  free((void *)list->combo_list);
  list->list_size = 0;
}

bool_t SettingsWindow::comboList(comboList_t *list, const char *tip,
                                 const char *const *item_tips) {
  bool_t is_changed = B_FALSE;
  if (!list || !list->combo_list || list->list_size == 0)
    return B_FALSE;
  if (list->selected < 0 ||
      list->selected >= static_cast<int>(list->list_size)) {
    list->selected = 0;
  }

  // Check if any entry requires XPImgWindow::fontChinese (only language_list).
  // All standard combos delegate directly to stock ImGee MouseWheelCombo for
  // full Lens-UI focus latching, ResizeNS across both preview header & popup,
  // and zero-flash click tooltip dismissal.
  bool has_chinese = false;
  for (size_t i = 0; i < list->list_size; i++) {
    if (list->combo_list[i].use_chinese) {
      has_chinese = true;
      break;
    }
  }

  if (!has_chinese) {
    std::vector<const char *> labels;
    labels.reserve(list->list_size);
    for (size_t i = 0; i < list->list_size; i++) {
      labels.push_back(_(list->combo_list[i].string));
    }
    const ImVec2 comboMin = ImGui::GetCursorScreenPos();
    const ImVec2 comboMax(comboMin.x + ImGui::CalcItemWidth(),
                          comboMin.y + ImGui::GetFrameHeight());
    if (ImGui::MouseWheelCombo(list->name, &list->selected, labels.data(),
                               static_cast<int>(labels.size()), -1, false,
                               item_tips)) {
      is_changed = B_TRUE;
    }
    if (tip && tip[0] != '\0') {
      const bool popupOpen =
          ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
      const bool overClosed =
          !popupOpen && !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
          !ImGui::IsItemActive() &&
          ImGui::IsMouseHoveringRect(comboMin, comboMax) &&
          ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
      if (popupOpen || ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
          ImGui::IsItemActive() || is_changed) {
        ImGui::TimedTooltip::ClearActiveTooltip();
      } else {
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4.0f, 2.0f));
        ImGui::TimedTooltip::TextMDProxy(ImGui::GetID(list->name), overClosed,
                                         "%s", tip);
        ImGui::PopStyleVar();
      }
    }
    return is_changed;
  }

  // Custom multi-font path (language_list with Chinese glyph entry)
  const ImVec2 comboMin = ImGui::GetCursorScreenPos();
  const ImVec2 comboMax(comboMin.x + ImGui::CalcItemWidth(),
                        comboMin.y + ImGui::GetFrameHeight());
  comboList_t_ combo_previous = list->combo_list[list->selected];
  if (combo_previous.use_chinese) {
    ImGui::PushFont(XPImgWindow::fontChinese, 0.0f);
  }

  bool_t lang_combo =
      ImGui::BeginCombo(list->name, _(combo_previous.string), 0);
  if (combo_previous.use_chinese) {
    ImGui::PopFont();
  }
  if (!lang_combo) {
    if (ImGui::CycleItemOnMouseWheel(&list->selected,
                                     static_cast<int>(list->list_size), false,
                                     true)) {
      is_changed = B_TRUE;
    }
    if (tip && tip[0] != '\0') {
      const bool popupOpen =
          ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
      const bool overClosed =
          !popupOpen && !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
          !ImGui::IsItemActive() && ImGui::IsItemHovered();
      if (popupOpen || ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
          ImGui::IsItemActive() || is_changed) {
        ImGui::TimedTooltip::ClearActiveTooltip();
      } else {
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4.0f, 2.0f));
        ImGui::TimedTooltip::TextMDProxy(ImGui::GetID(list->name), overClosed,
                                         "%s", tip);
        ImGui::PopStyleVar();
      }
    }
  } else {
    ImGui::TimedTooltip::ClearActiveTooltip();
    ImGui::TimedTooltip::MarkItemInteracted();
    ImGui::SetWindowFontScale(prefs_chrome_state().GetZoom());
    const bool popupHovered =
        ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    const bool previewHovered =
        ImGui::IsMouseHoveringRect(comboMin, comboMax, false);
    if (popupHovered || previewHovered) {
      ImGui::Detail::SetActiveMouseCursor(ImGuiMouseCursor_ResizeNS);
      float wheel = ImGui::GetMouseWheelV(true);
      if (wheel != 0.0f && list->list_size > 1) {
        int step = (wheel < 0.0f) ? 1 : -1;
        int next = list->selected + step;
        if (next < 0)
          next = 0;
        if (next >= static_cast<int>(list->list_size))
          next = static_cast<int>(list->list_size) - 1;
        if (next != list->selected) {
          list->selected = next;
          is_changed = B_TRUE;
        }
      }
    }
    for (int i = 0; i < static_cast<int>(list->list_size); i++) {
      bool is_selected = (i == list->selected);
      if (list->combo_list[i].use_chinese) {
        ImGui::PushFont(XPImgWindow::fontChinese, 0.0f);
      }
      if (ImGui::Selectable(_(list->combo_list[i].string), is_selected)) {
        is_changed = (list->selected != i);
        list->selected = i;
      }
      if (ImGui::IsItemHovered()) {
        ImGui::Detail::SetActiveMouseCursor(ImGuiMouseCursor_ResizeNS);
      }
      if (list->combo_list[i].use_chinese) {
        ImGui::PopFont();
      }
      if (is_selected) {
        ImGui::SetItemDefaultFocus();
      }
    }
    ImGui::EndCombo();
  }
  return is_changed;
}

void SettingsWindow::CenterText(const char *text) {
  ImVec2 windowSize = ImGui::GetContentRegionAvail();
  ImVec2 textSize = ImGui::CalcTextSize(text);

  // Calculate horizontal position to center the text
  float textPosX = ImGui::GetCursorPosX() + (windowSize.x - textSize.x) * 0.5f;

  // Make sure it doesn't go out of bounds
  if (textPosX > 0.0f)
    ImGui::SetCursorPosX(textPosX);

  ImGui::TextUnformatted(text);
}

bool SettingsWindow::CenterButton(const char *text) {
  ImVec2 avail = ImGui::GetContentRegionAvail();
  ImVec2 textSize = ImGui::CalcTextSize(text);
  float btnW = textSize.x + ImGui::GetStyle().FramePadding.x * 2.0f;

  // Calculate horizontal position to center the button
  float btnPosX = ImGui::GetCursorPosX() + (avail.x - btnW) * 0.5f;

  // Make sure it doesn't go out of bounds
  if (btnPosX > 0.0f)
    ImGui::SetCursorPosX(btnPosX);

  return ImGui::ButtonLink(text);
}

void SettingsWindow::Tooltip(const char *tip) {
  if (tip && tip[0] != '\0') {
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4.0f, 2.0f));
    ImGui::TimedTooltip::Markdown::Text("%s", tip);
    ImGui::PopStyleVar();
  }
}

void SettingsWindow::LabelWithTooltip(const char *label, const char *tip) {
  if (tip && tip[0] != '\0') {
    ImGui::TextLink(label);
    Tooltip(tip);
  } else {
    ImGui::TextUnformatted(label);
  }
}

bool_t SettingsWindow::CheckboxWithTooltip(const char *id, bool_t *val,
                                           const char *tip) {
  bool b = (*val != B_FALSE);
  bool changed = ImGui::MouseWheelCheckbox(id, &b);
  if (changed) {
    *val = b ? B_TRUE : B_FALSE;
  }
  Tooltip(tip);
  return changed ? B_TRUE : B_FALSE;
}

bool_t SettingsWindow::ToggleWithTooltip(const char *label_id, bool_t *val,
                                         const char *tip) {
  bool b = (*val != B_FALSE);
  bool changed = ImGui::ToggleButton(label_id, &b);
  if (changed) {
    *val = b ? B_TRUE : B_FALSE;
  }
  Tooltip(tip);
  return changed ? B_TRUE : B_FALSE;
}

void SettingsWindow::drawInterfaceModeToggle(const char *id) {
  // Left = Magic Squares, Right = Ground Operations (preserving exact mode semantics)
  bool isGroundOps = !bp_interface_mode_uses_legacy_magic_squares(
      static_cast<bp_interface_mode_t>(pushback_interface_mode));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
  if (ImGui::ToggleButtons(id, &isGroundOps, _("Magic Squares"),
                           _("Ground Operations"))) {
    bp_interface_mode_t requested = isGroundOps
                                        ? BP_INTERFACE_MODE_GROUND_OPS
                                        : BP_INTERFACE_MODE_LEGACY_MAGIC_SQUARES;
    if (bp_set_interface_mode(requested)) {
      pushback_interface_mode = requested;
    } else {
      pushback_interface_mode = bp_get_interface_mode();
    }
    pushback_interface_list.selected = pushback_interface_mode;
  }
  ImGui::PopStyleVar();
  {
    const bool togHov = ImGui::IsItemHovered();
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(3.0f, 2.0f));
    ImGui::TimedTooltip::TextMDProxy(ImGui::GetID("##bpb_iface_toggle_tip"),
                                     togHov, "%s",
                                     _(pushback_interface_tooltip));
    ImGui::PopStyleVar();
  }
}

ImGuiWindowFlags_ SettingsWindow::beforeBegin() {
  ImGui::WindowChromeState &chrome = prefs_chrome_state();
  if (!mChromeThemeApplied) {
    ImGui::ApplyWindowChromeTheme(chrome.theme_index);
    mChromeThemeApplied = true;
  }
  const ImGui::WindowChromeHost host =
      ImgWindowChrome::MakeHost(*this, IsResizableDecoration(), true,
                                WindowAnchor::TopLeft(), 0.0f);
  ImgWindowChrome::PrepareFrameStyle(*this, host, chrome);

  return static_cast<ImGuiWindowFlags_>(ImGuiWindowFlags_NoScrollbar |
                                        ImGuiWindowFlags_NoScrollWithMouse);
}

void SettingsWindow::buildInterface() {
  // Seamlessly move already-open Preferences into VR (or back to 2D) on live VR mode switches.
  const bool vrNow = IsVREnabled();
  if (vrNow != mLastVrEnabled || (vrNow && !IsInVR())) {
    mLastVrEnabled = vrNow;
    DeferSafeAction([this]() { moveForVR(); });
  }

  if (is_chinese) {
    ImGui::PushFont(XPImgWindow::fontChinese, 0.0f);
  }

  ImGui::WindowChromeState &chrome = prefs_chrome_state();
  mChromeConfig.title = _("BetterPushback Preferences");
  const ImGui::WindowChromeHost host =
      ImgWindowChrome::MakeHost(*this, IsResizableDecoration(), true,
                                WindowAnchor::TopLeft(), 0.0f);

  ImGui::DrawWindowChromeBackdrop(host, chrome);
  const ImGui::WindowChromeActions act =
      ImGui::DrawWindowChromeBar(mChromeConfig, host, chrome);

  ImgWindowChrome::ApplyActions(*this, mChromeConfig, host, chrome, act, true,
                                false);
  if (act.theme_changed || act.glass_changed || act.opacity_changed ||
      act.zoom_committed || act.cursors_changed || act.fit_requested ||
      act.popout_toggled) {
    MarkUserStateDirty();
  }

  if (ImGui::BeginZoomedViewport("##bpb_prefs_body", chrome.viewport,
                                 ImVec2(0.0f, 0.0f), ImGuiWindowFlags_None)) {
    buildPreferencesContent();
  }
  ImGui::EndZoomedViewport(chrome.viewport);

  if (is_chinese) {
    ImGui::PopFont();
  }

  if (act.close_requested) {
    bp_ui_prefs_save_if_dirty();
    SetVisible(B_FALSE);
    set_pref_widget_status(B_FALSE);
  }

  setup_view_callback_is_alive = B_TRUE;
}

void SettingsWindow::buildPreferencesContent() {
  const float zoom = prefs_chrome_state().GetZoom();
  const ImGuiStyle &baseStyle = ImGui::GetStyle();
  const float scaledFramePadY = (std::max)(1.0f, std::floor(baseStyle.FramePadding.y * zoom));
  const float scaledItemSpY = (std::max)(1.0f, std::floor(baseStyle.ItemSpacing.y * zoom));
  const float scaledWinPadY = (std::max)(2.0f, std::floor(8.0f * zoom));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ROUNDED);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(baseStyle.FramePadding.x, scaledFramePadY));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                      ImVec2(baseStyle.ItemSpacing.x, scaledItemSpY));
  // Exact height of the footer rendered after EndTabBar():
  //   spacing + lower panel + gap + COPYRIGHT_TITLE + COPYRIGHT1 + COPYRIGHT2 + TOOLTIP_HINT + bottom pad
  const float lineH = ImGui::GetTextLineHeightWithSpacing();
  const float singleFrameH = ImGui::GetFrameHeight();
  const float footerTextGap = std::round(6.0f * zoom);
  const float boxPadY = std::round(5.0f * zoom);
  // Fixed analytical height for the unified Pushback Interface panel -- identical
  // for both Ground Operations and Magic Squares (2-row table + 1 bottom toggle)
  // so toggling modes causes zero height change and zero layout bounce.
  const float ifaceBoxH = std::ceil(
      boxPadY * 2.0f +
      singleFrameH + scaledItemSpY +
      1.0f + scaledItemSpY +
      ImGui::GetTextLineHeight() + scaledItemSpY +
      (singleFrameH + baseStyle.CellPadding.y * 2.0f) * 2.0f + scaledItemSpY +
      singleFrameH + 4.0f);
  const bool isLegacyMode = bp_interface_mode_uses_legacy_magic_squares(
      static_cast<bp_interface_mode_t>(pushback_interface_mode));
  const float exactLowerPanelH =
      ifaceBoxH + baseStyle.CellPadding.y * 2.0f + scaledItemSpY;
  const float footerHeight =
      scaledItemSpY + exactLowerPanelH + footerTextGap + scaledItemSpY +
      lineH * 4.0f + 6.0f;

  auto setupTwoColTable = [&](float labelWeight = 0.38f) {
    ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, labelWeight);
    ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthStretch, 1.0f - labelWeight);
  };

  char curAcf[512] = "";
  char curAcfPath[512] = "";
  XPLMGetNthAircraftModel(0, curAcf, curAcfPath);
  std::string acfUiFull;
  bool acfHasUiName = false;
  {
    static bool sUiNameDrChecked = false;
    static XPLMDataRef sUiNameDr = nullptr;
    if (!sUiNameDrChecked) {
      sUiNameDr = XPLMFindDataRef("sim/aircraft/view/acf_ui_name");
      sUiNameDrChecked = true;
    }
    if (sUiNameDr != nullptr) {
      char buf[256] = "";
      int n = XPLMGetDatab(sUiNameDr, buf, 0, static_cast<int>(sizeof(buf) - 1));
      if (n > 0) {
        if (n >= static_cast<int>(sizeof(buf))) {
          n = static_cast<int>(sizeof(buf) - 1);
        }
        buf[n] = '\0';
        const char *s = buf;
        while (*s && std::isspace(static_cast<unsigned char>(*s))) ++s;
        const char *e = s + std::strlen(s);
        while (e > s && std::isspace(static_cast<unsigned char>(*(e - 1)))) --e;
        if (e > s) {
          std::string cand(s, static_cast<size_t>(e - s));
          std::string lower = cand;
          for (char &ch : lower) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          }
          if (lower != "none" && lower != "n/a" && lower != "unknown" &&
              lower != "untitled") {
            acfUiFull = std::move(cand);
            acfHasUiName = true;
          }
        }
      }
    }
    if (acfUiFull.empty() && curAcf[0] != '\0') {
      acfUiFull = curAcf;
    }
  }
  std::string acfTabDisplay;
  if (per_aircraft_is_global) {
    acfTabDisplay = _("All aircraft (global)");
  } else if (!acfUiFull.empty()) {
    acfTabDisplay = acfUiFull;
    if (acfTabDisplay.size() > 28) {
      size_t cut = 25;
      while (cut > 0 &&
             (static_cast<unsigned char>(acfTabDisplay[cut]) & 0xC0) == 0x80) {
        --cut;
      }
      acfTabDisplay = acfTabDisplay.substr(0, cut) + "...";
    }
  } else {
    acfTabDisplay = _("Current aircraft");
  }
  const std::string acfTabLabel =
      std::string(ICON_FA_PLANE " ") + acfTabDisplay + "###bpb_tab_acf";

  const char *const kTabNames[3] = {
      _("Interface & Audio"), acfTabDisplay.c_str(), _("Miscellaneous")
  };
  auto drawTabNavButtons = [&](int curTab) {
    ImGui::PushFontRole(ImGui::ImFontRole::Small);
    const float btnH = ImGui::GetFrameHeight();
    const float btnW = btnH + std::round(12.0f * zoom);
    const float minY = ImGui::GetCursorPosY() + std::round(2.0f * zoom);
    const float pinnedY = ImGui::GetWindowHeight() - btnH - scaledWinPadY;
    if (pinnedY > minY) {
      ImGui::SetCursorPosY(pinnedY);
    }
    const float leftX = ImGui::GetCursorPosX();
    const float rightX = leftX + ImGui::GetContentRegionAvail().x - btnW;

    const bool hasPrev = (curTab > 0);
    ImGui::BeginDisabled(!hasPrev);
    if (ImGui::ButtonLink(ICON_FA_ARROW_LEFT "##bpb_tab_prev",
                          ImVec2(btnW, btnH))) {
      mPendingTab = curTab - 1;
    }
    if (hasPrev) {
      ImGui::TimedTooltip::Markdown::Text("Previous tab: **%s**",
                                          kTabNames[curTab - 1]);
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (rightX > ImGui::GetCursorPosX()) {
      ImGui::SetCursorPosX(rightX);
    }
    const bool hasNext = (curTab < 2);
    ImGui::BeginDisabled(!hasNext);
    if (ImGui::ButtonLink(ICON_FA_ARROW_RIGHT "##bpb_tab_next",
                          ImVec2(btnW, btnH))) {
      mPendingTab = curTab + 1;
    }
    if (hasNext) {
      ImGui::TimedTooltip::Markdown::Text("Next tab: **%s**",
                                          kTabNames[curTab + 1]);
    }
    ImGui::EndDisabled();
    ImGui::PopFontRole();
  };

  if (mCrewVolPreviewAt > 0.0f && XPLMGetElapsedTime() >= mCrewVolPreviewAt) {
    mCrewVolPreviewAt = -1.0f;
    msg_preview_volume(bp_ground_crew_audio_volume);
  }

  const int requestedTab = mPendingTab;
  mPendingTab = -1;

  static const char *const kCrewLangTips[] = {
      "Prefer your language where available locally, otherwise use English.",
      "Always speak your UI language regardless of airport country.",
      "Always speak English at every airport."
  };
  static const char *const kGroundOpsSizeTips[] = {
      "Standard compact Ground Operations panel scale.",
      "Larger Ground Operations panel for high-DPI or wide displays.",
      "Extra-large Ground Operations panel for maximum readability."
  };
  static const char *const kDoorsCheckTips[] = {
      "Wait for doors to close and GPU/ASU to disconnect, with a spoken warning.",
      "Wait for doors to close and GPU/ASU to disconnect without a spoken warning.",
      "Disable door, GPU, and ASU status checks."
  };
  static const char *const kHideMagicGlobalTips[] = {
      "Use each aircraft's individual Magic Squares visibility setting.",
      "Always hide Magic Squares across all aircraft.",
      "Always show Magic Squares across all aircraft."
  };
  static const char *const kSpeedTips[] = {
      "Realistic 1x pushback speed.",
      "50% faster pushback (1.5x).",
      "Double pushback speed (2x)."
  };

  if (ImGui::BeginTabBar("MyTabBar")) {
    // Tab 1: Interface & Audio (2-column Language/Crew + Audio Devices/Display)
    bool tab1 = ImGui::BeginTabItem(
        _("Interface & Audio"), nullptr,
        (requestedTab == 0) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
    ImGui::AttachItemCursor(ImGuiMouseCursor_Hand);
    Tooltip(_("Language, ground crew voice & volume, and OpenAL output devices."));
    if (tab1) {
      const float tabChildHeight =
          (std::max)(120.0f, ImGui::GetContentRegionAvail().y - footerHeight);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                          ImVec2(8.0f, scaledWinPadY));
      ImGui::BeginChild("FixedHeightArea1", ImVec2(0, tabChildHeight), true);
      ImGui::SetWindowFontScale(zoom);

      // Generous 16px horizontal cell padding (+12px per side over default 4px)
      // pushes Column B left and Column C right cleanly away from the center divider.
      ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,
                          ImVec2(std::round(16.0f * zoom), baseStyle.CellPadding.y));
      if (ImGui::BeginTable("##bpb_tab1_cols", 2,
                            ImGuiTableFlags_SizingStretchSame |
                                ImGuiTableFlags_BordersInnerV,
                            ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
        ImGui::TableNextRow();

        // Left Column: Language & Ground Crew
        ImGui::TableSetColumnIndex(0);
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        ImGui::TextUnformatted(_("Language & Ground Crew"));
        ImGui::PopFontRole();
        ImGui::Separator();
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, baseStyle.CellPadding);
        if (ImGui::BeginTable("##tab1_lang_tbl", 2,
                              ImGuiTableFlags_SizingStretchProp,
                              ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
          setupTwoColTable(0.35f);

          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          ImGui::TextUnformatted(_("User interface"));
          if (is_chinese) {
            ImGui::PopFont();
          }
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (comboList(&language_list)) {
            conf_set_str(bp_conf, "lang",
                         language_list.combo_list[language_list.selected].value);
          }
          if (is_chinese) {
            ImGui::PushFont(XPImgWindow::fontChinese, 0.0f);
          }

          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          LabelWithTooltip(_("Ground crew audio"), _(crew_language_tooltip));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (comboList(&crew_lang_list, _(crew_language_tooltip),
                        kCrewLangTips)) {
            conf_set_i(bp_conf, "lang_pref", crew_lang_list.selected);
          }

          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          LabelWithTooltip(_("Crew audio volume"),
                           _(ground_crew_audio_volume_tooltip));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          float temp = bp_ground_crew_audio_volume * 100.0f;
          const bool crewVolChanged = ImGui::MouseWheelSliderWithReset(
              "##ground_crew_audio_volume", &temp, 100.0f, 10.0f, 100.0f,
              "%.0f %%", ImGuiSliderFlags_AlwaysClamp, 5.0f);
          if (crewVolChanged) {
            bp_ground_crew_audio_volume = temp / 100.0f;
            conf_set_f(bp_conf, "ground_crew_audio_volume",
                       bp_ground_crew_audio_volume);
          }
          if (ImGui::IsItemDeactivatedAfterEdit()) {
            mCrewVolPreviewAt = -1.0f;
            msg_preview_volume(bp_ground_crew_audio_volume);
          } else if (crewVolChanged && !ImGui::IsItemActive()) {
            mCrewVolPreviewAt = XPLMGetElapsedTime() + 0.22f;
          }
          Tooltip(_(ground_crew_audio_volume_tooltip));

          ImGui::EndTable();
        }
        ImGui::PopStyleVar();

        // Right Column: Audio Devices & Display
        ImGui::TableSetColumnIndex(1);
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        ImGui::TextUnformatted(_("Audio Devices & Display"));
        ImGui::PopFontRole();
        ImGui::Separator();
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, baseStyle.CellPadding);
        if (ImGui::BeginTable("##tab1_dev_tbl", 2,
                              ImGuiTableFlags_SizingStretchProp,
                              ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
          setupTwoColTable(0.38f);

          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          ImGui::TextUnformatted(_("Radio output device"));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (comboList(&radio_device_list)) {
            if (radio_device_list.selected == 0) {
              conf_set_str(bp_conf, "radio_device", NULL);
            } else {
              conf_set_str(
                  bp_conf, "radio_device",
                  radio_device_list.combo_list[radio_device_list.selected].value);
            }
          }

          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          ImGui::TextUnformatted(_("Sound output device"));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (comboList(&sound_device_list)) {
            if (sound_device_list.selected == 0) {
              conf_set_str(bp_conf, "sound_device", NULL);
            } else {
              conf_set_str(
                  bp_conf, "sound_device",
                  sound_device_list.combo_list[sound_device_list.selected].value);
            }
          }

          if (monitor_list.list_size) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            LabelWithTooltip(_("UI monitor #"), _(monitor_tooltip));
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (comboList(&monitor_list, _(monitor_tooltip))) {
              conf_set_i(bp_conf, "monitor_id", monitor_list.selected - 1);
            }
          }

          ImGui::EndTable();
        }
        ImGui::PopStyleVar();

        ImGui::EndTable();
      }
      ImGui::PopStyleVar();

      drawTabNavButtons(0);
      ImGui::EndChild();
      ImGui::PopStyleVar();
      ImGui::EndTabItem();
    }

    // Tab 2: Current aircraft settings
    // Color language: green (#2e7d32) Bold = human-readable UI name (acf_ui_name);
    // dark blue-teal (#174a5c) Monospace = .acf filename fallback.
    bool tab2 = false;
    {
      const bool useGreenTab = !per_aircraft_is_global && acfHasUiName;
      const bool useTealTab =
          !per_aircraft_is_global && !acfHasUiName && (curAcf[0] != '\0');
      if (useGreenTab) {
        ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(0.140f, 0.355f, 0.155f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(0.224f, 0.580f, 0.243f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(0.180f, 0.490f, 0.196f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
      } else if (useTealTab) {
        ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(0.039f, 0.329f, 0.392f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(0.078f, 0.518f, 0.612f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(0.051f, 0.431f, 0.510f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        ImGui::PushFontRole(ImGui::ImFontRole::MonospaceMedium);
      }
      tab2 = ImGui::BeginTabItem(
          acfTabLabel.c_str(), nullptr,
          (requestedTab == 1) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
      if (useGreenTab || useTealTab) {
        ImGui::PopFontRole();
        ImGui::PopStyleColor(4);
      }
    }
    ImGui::AttachItemCursor(ImGuiMouseCursor_Hand);
    Tooltip(_("Per-aircraft pushback behavior: auto-disconnect, parking brake check, doors/GPU/ASU check, and plugin exclusions."));
    if (tab2) {
      const float tabChildHeight =
          (std::max)(120.0f, ImGui::GetContentRegionAvail().y - footerHeight);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                          ImVec2(8.0f, scaledWinPadY));
      ImGui::BeginChild("FixedHeightArea2", ImVec2(0, tabChildHeight), true);
      ImGui::SetWindowFontScale(zoom);

      // Show the active aircraft scope clearly at the top of Tab 2:
      // green bold badge = UI aircraft name; dark blue-teal monospace badge = .acf filename.
      {
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        ImGui::TextUnformatted(_("Applies to:"));
        ImGui::PopFontRole();
        ImGui::SameLine(0.0f, std::round(6.0f * zoom));
        if (per_aircraft_is_global) {
          ImGui::Markdown::Text("<badge=#5c6bc0 bold>GLOBAL (per_aircraft_is_global)</badge>");
        } else if (acfHasUiName) {
          const std::string acfBadge =
              std::string("<badge=#2e7d32 bold>") + acfUiFull + "</badge>";
          ImGui::Markdown::Text(acfBadge);
          if (curAcf[0] != '\0') {
            ImGui::SameLine(0.0f, std::round(6.0f * zoom));
            static const ImVec4 kAcfFileBg(0.051f, 0.431f, 0.510f, 1.0f);  // #0d6e82 bright ocean blue-teal
            static const ImVec4 kAcfFileFg(1.0f, 1.0f, 1.0f, 1.0f);
            ImGui::PushFontRole(ImGui::ImFontRole::MonospaceMedium);
            ImGui::Badge(curAcf, kAcfFileBg, &kAcfFileFg);
            ImGui::PopFontRole();
          }
        } else if (curAcf[0] != '\0') {
          static const ImVec4 kAcfFileBg(0.051f, 0.431f, 0.510f, 1.0f);  // #0d6e82 bright ocean blue-teal
          static const ImVec4 kAcfFileFg(1.0f, 1.0f, 1.0f, 1.0f);
          ImGui::PushFontRole(ImGui::ImFontRole::MonospaceMedium);
          ImGui::Badge(curAcf, kAcfFileBg, &kAcfFileFg);
          ImGui::PopFontRole();
        } else {
          ImGui::Markdown::Text("<badge=#607d8b bold>No aircraft loaded</badge>");
        }
      }
      ImGui::Separator();
      ImGui::Dummy(ImVec2(0.0f, std::round(2.0f * zoom)));

      ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,
                          ImVec2(std::round(16.0f * zoom), baseStyle.CellPadding.y));
      if (ImGui::BeginTable("##bpb_tab2_cols", 2,
                            ImGuiTableFlags_SizingStretchProp |
                                ImGuiTableFlags_BordersInnerV,
                            ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
        ImGui::TableSetupColumn("Behavior", ImGuiTableColumnFlags_WidthStretch, 0.42f);
        ImGui::TableSetupColumn("Checks", ImGuiTableColumnFlags_WidthStretch, 0.58f);
        ImGui::TableNextRow();

        // Left Column: Per-aircraft switches
        ImGui::TableSetColumnIndex(0);
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        ImGui::TextUnformatted(_("Pushback Behavior"));
        ImGui::PopFontRole();
        ImGui::Separator();
        {
          const std::string discoLabel =
              std::string(_("Auto disconnect when done")) +
              "##disco_when_done_cbox";
          if (ToggleWithTooltip(discoLabel.c_str(), &disco_when_done,
                                _(disco_when_done_tooltip))) {
            conf_set_b_per_acf((char *)"disco_when_done", disco_when_done);
          }

          const std::string brakeLabel =
              std::string(_("Ignore \"parking brake set\" check")) +
              "##ignore_check_park_cbox";
          if (ToggleWithTooltip(brakeLabel.c_str(), &ignore_park_brake,
                                _(ignore_park_brake_tooltip))) {
            conf_set_b_per_acf((char *)"ignore_park_brake", ignore_park_brake);
          }
        }

        // Right Column: Per-aircraft checks & exclusions (proportionally sized)
        ImGui::TableSetColumnIndex(1);
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        ImGui::TextUnformatted(_("Checks & Exclusions"));
        ImGui::PopFontRole();
        ImGui::Separator();
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, baseStyle.CellPadding);
        if (ImGui::BeginTable("##aircraft_settings", 2,
                              ImGuiTableFlags_SizingStretchProp,
                              ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
          setupTwoColTable(0.38f);

          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          LabelWithTooltip(_("Doors/GPU/ASU check"), _(doors_check_tooltip));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (comboList(&doors_check_list, _(doors_check_tooltip),
                        kDoorsCheckTips)) {
            conf_set_i_per_acf((char *)"doors_check", doors_check_list.selected);
          }

          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          LabelWithTooltip(_("ACF Plugin Exclusion"), _(plugin_acf_tooltip));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (comboList(&plg_acf_list, _(plugin_acf_tooltip))) {
            if (plg_acf_list.selected == 0) {
              conf_set_str_per_acf((char *)"plg_acf_to_exclude", NULL);
            } else {
              conf_set_str_per_acf(
                  (char *)"plg_acf_to_exclude",
                  (char *)plg_acf_list.combo_list[plg_acf_list.selected].value);
            }
          }

          ImGui::EndTable();
        }
        ImGui::PopStyleVar();

        ImGui::EndTable();
      }
      ImGui::PopStyleVar();

      ImGui::Dummy(ImVec2(0.0f, std::round(6.0f * zoom)));
      ImGui::PushFontRole(ImGui::ImFontRole::Small);
      ImGui::TextDisabled(
          "%s",
          _("Note: per-aircraft Magic Squares visibility and height are "
            "located inside the Pushback Interface box below."));
      ImGui::PopFontRole();

      drawTabNavButtons(1);
      ImGui::EndChild();
      ImGui::PopStyleVar();
      ImGui::EndTabItem();
    }

    // Tab 3: Miscellaneous (2-column toggles + 2-column compact speed & eye-tracker controls)
    bool tab3 = ImGui::BeginTabItem(
        _("Miscellaneous"), nullptr,
        (requestedTab == 2) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
    ImGui::AttachItemCursor(ImGuiMouseCursor_Hand);
    Tooltip(_("Marshaller display, pushback speed, tug staging, route recall, and eye-tracker exclusion."));
    if (tab3) {
      const float tabChildHeight =
          (std::max)(120.0f, ImGui::GetContentRegionAvail().y - footerHeight);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                          ImVec2(8.0f, scaledWinPadY));
      ImGui::BeginChild("FixedHeightArea3", ImVec2(0, tabChildHeight), true);
      ImGui::SetWindowFontScale(zoom);

      // Two clean columns of ToggleButtons right beside their labels.
      if (ImGui::BeginTable("##misc_toggles", 2,
                            ImGuiTableFlags_SizingStretchSame |
                                ImGuiTableFlags_BordersInnerV |
                                ImGuiTableFlags_PadOuterX,
                            ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        ImGui::TextUnformatted(_("Ground Handling & Routes"));
        ImGui::PopFontRole();
        ImGui::Separator();
        {
          const std::string marshLabel =
              std::string(_("Display marshaller")) + "##display_marshaller";
          if (ToggleWithTooltip(marshLabel.c_str(), &display_marshaller,
                                _(display_marshaller_tooltip))) {
            (void)conf_set_b(bp_conf, "display_marshaller", display_marshaller);
          }

          const std::string routesLabel =
              std::string(_("Legacy route recall")) + "##legacy_route_recall";
          (void)ToggleWithTooltip(routesLabel.c_str(), &legacy_routes,
                                  _(legacy_routes_tooltip));

          const std::string fastLabel =
              std::string(_("Fast Ground Handling")) + "##fast_ground_handling";
          (void)ToggleWithTooltip(fastLabel.c_str(), &fast_ground_handling,
                                  _(fast_ground_handling_tooltip));
        }

        ImGui::TableSetColumnIndex(1);
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        ImGui::TextUnformatted(_("Tug Staging"));
        ImGui::PopFontRole();
        ImGui::Separator();
        {
          const std::string connLabel =
              std::string(_("Always connect the tug first")) +
              "##always_connect_cbox";
          if (ToggleWithTooltip(connLabel.c_str(), &always_connect_tug_first,
                                _(always_connect_tug_first_tooltip))) {
            (void)conf_set_b(bp_conf, "always_connect_tug_first",
                             always_connect_tug_first);
          }

          const std::string nearLabel =
              std::string(_("Tug starts near the aircraft")) +
              "##tug_starts_next_plane";
          if (ToggleWithTooltip(nearLabel.c_str(), &tug_starts_next_plane,
                                _(tug_starts_next_plane_tooltip))) {
            (void)conf_set_b(bp_conf, "tug_starts_next_plane",
                             tug_starts_next_plane);
          }

          if (xp11_only) {
            bool_t hide_ = (!dont_hide) ? B_TRUE : B_FALSE;
            const std::string xp11Label =
                std::string(_("Hide default X-Plane 11 tug")) +
                "##hide_xp11_tug_cbox";
            if (ToggleWithTooltip(xp11Label.c_str(), &hide_,
                                  _(hide_xp11_tug_tooltip))) {
              dont_hide = (!hide_) ? B_TRUE : B_FALSE;
              conf_set_b(bp_conf, "dont_hide_xp11_tug", dont_hide);
            }
          }
        }
        ImGui::EndTable();
      }

      ImGui::Dummy(ImVec2(0.0f, std::round(2.0f * zoom)));
      ImGui::Separator();
      ImGui::Dummy(ImVec2(0.0f, std::round(2.0f * zoom)));

      // Compact 2-column row for Pushback speed & Eye Tracker Plugin Exclusion (no 500px stretch)
      ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,
                          ImVec2(std::round(16.0f * zoom), baseStyle.CellPadding.y));
      if (ImGui::BeginTable("##misc_bottom_cols", 2,
                            ImGuiTableFlags_SizingStretchSame |
                                ImGuiTableFlags_BordersInnerV,
                            ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, baseStyle.CellPadding);
        if (ImGui::BeginTable("##misc_speed_tbl", 2,
                              ImGuiTableFlags_SizingStretchProp,
                              ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
          setupTwoColTable(0.36f);
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          LabelWithTooltip(_("Pushback speed"), _(pushback_speed_tooltip));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          const char *speed_choices[] = {_("Normal (1x)"), _("1.5x"), _("2x")};
          (void)ImGui::MouseWheelComboWithReset("##pushback_time_factor",
                                                &pushback_speed_selection, 0,
                                                speed_choices, 3, -1, false,
                                                nullptr, kSpeedTips);
          {
            const ImVec2 rMin = ImGui::GetItemRectMin();
            const ImVec2 rMax = ImGui::GetItemRectMax();
            const float resetZoneW = ImGui::GetFrameHeight() * 1.25f;
            const bool popupOpen =
                ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
            const bool overClosedCombo =
                !popupOpen && !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                (rMax.x - resetZoneW > rMin.x) &&
                ImGui::IsMouseHoveringRect(
                    rMin, ImVec2(rMax.x - resetZoneW, rMax.y)) &&
                ImGui::IsWindowHovered(
                    ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            ImGui::TimedTooltip::TextMDProxy(
                ImGui::GetID("##pushback_speed_closed_tip"), overClosedCombo,
                "%s", _(pushback_speed_tooltip));
          }
          ImGui::EndTable();
        }
        ImGui::PopStyleVar();

        ImGui::TableSetColumnIndex(1);
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, baseStyle.CellPadding);
        if (ImGui::BeginTable("##misc_eyetrack_tbl", 2,
                              ImGuiTableFlags_SizingStretchProp,
                              ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
          setupTwoColTable(0.40f);
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::AlignTextToFramePadding();
          LabelWithTooltip(_("Eye Tracker Exclusion"),
                           _(eye_tracker_tooltip));
          ImGui::TableNextColumn();
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (comboList(&plg_list, _(eye_tracker_tooltip))) {
            if (plg_list.selected == 0) {
              conf_set_str(bp_conf, "plg_to_exclude", NULL);
            } else {
              conf_set_str(bp_conf, "plg_to_exclude",
                           plg_list.combo_list[plg_list.selected].value);
            }
          }
          ImGui::EndTable();
        }
        ImGui::PopStyleVar();

        ImGui::EndTable();
      }
      ImGui::PopStyleVar();

      drawTabNavButtons(2);
      ImGui::EndChild();
      ImGui::PopStyleVar();
      ImGui::EndTabItem();
    }

    // End the tab bar
    ImGui::EndTabBar();
  }
  ImGui::Spacing();
  const bool save_blocked = !preferences_save_allowed(save_disabled);
  const std::string saveText =
      std::string(ICON_FA_SAVE " ") + _("Save preferences");
  const std::string guideText =
      std::string(ICON_FA_BOOK_OPEN " ") + _("User Guide");

  // Unified lower bar: Save / User Guide centered horizontally & vertically in the left 40%,
  // paired with the unified fixed-height Pushback Interface panel on the right 60%.
  if (ImGui::BeginTable("##bpb_lower_bar", 4, ImGuiTableFlags_SizingStretchProp,
                        ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
    ImGui::TableSetupColumn("LeftPad", ImGuiTableColumnFlags_WidthStretch, 0.07f);
    ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthStretch, 0.26f);
    ImGui::TableSetupColumn("RightPad", ImGuiTableColumnFlags_WidthStretch, 0.07f);
    ImGui::TableSetupColumn("Interface", ImGuiTableColumnFlags_WidthStretch, 0.60f);
    ImGui::TableNextRow();

    // Centered left action column: stacked color-accented action buttons
    ImGui::TableSetColumnIndex(1);
    {
      const float btnsH = singleFrameH * 2.0f + scaledItemSpY;
      const float btnTopPad = std::floor((std::max)(0.0f, (ifaceBoxH - btnsH) * 0.5f));
      if (btnTopPad > 0.0f) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + btnTopPad);
      }
      const ImVec4 kSaveBtn(0.180f, 0.490f, 0.196f, 1.0f);
      const ImVec4 kSaveHov(0.224f, 0.580f, 0.243f, 1.0f);
      const ImVec4 kSaveAct(0.141f, 0.388f, 0.153f, 1.0f);
      const ImVec4 kGuideBtn(0.095f, 0.285f, 0.485f, 1.0f);
      const ImVec4 kGuideHov(0.130f, 0.365f, 0.600f, 1.0f);
      const ImVec4 kGuideAct(0.075f, 0.230f, 0.395f, 1.0f);
      const ImVec4 kWhiteTxt(1.0f, 1.0f, 1.0f, 1.0f);

      if (save_blocked) {
        ImGui::BeginDisabled();
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha,
                            ImGui::GetStyle().Alpha * BUTTON_DISABLED);
      }
      ImGui::PushStyleColor(ImGuiCol_Button, kSaveBtn);
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kSaveHov);
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, kSaveAct);
      ImGui::PushStyleColor(ImGuiCol_Text, kWhiteTxt);
      bool save_button = ImGui::Markdown::Button(
          saveText + "###save_prefs", ImVec2(-FLT_MIN, 0),
          _(save_prefs_tooltip));
      ImGui::PopStyleColor(4);
      if (save_blocked) {
        ImGui::PopStyleVar();
        ImGui::EndDisabled();
      }
      if (save_button)
        SaveConfig();

      // Add +6 boxels of breathing room between Save preferences and User Guide
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(6.0f * zoom));

      ImGui::PushStyleColor(ImGuiCol_Button, kGuideBtn);
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kGuideHov);
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, kGuideAct);
      ImGui::PushStyleColor(ImGuiCol_Text, kWhiteTxt);
      if (ImGui::Markdown::Button(
              guideText + "###open_user_guide", ImVec2(-FLT_MIN, 0),
              _("Open or close the searchable in-sim BetterPushback User Guide "
                "(also available under Plugins > Better Pushback > View Documentation)."))) {
        DeferCommand(user_guide_cmd);
      }
      ImGui::PopStyleColor(4);
    }

    // Right column: Unified fixed-height Pushback Interface panel (identical layout & height in both modes)
    ImGui::TableSetColumnIndex(3);
    {
      const bool curLegacy = isLegacyMode;
      ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                          ImVec2(std::round(8.0f * zoom), boxPadY));
      if (ImGui::BeginChild("##bpb_iface_master", ImVec2(-FLT_MIN, ifaceBoxH),
                            ImGuiChildFlags_Borders,
                            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::SetWindowFontScale(zoom);
        ImGui::AlignTextToFramePadding();
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        LabelWithTooltip(_("Pushback Interface"), _(pushback_interface_tooltip));
        ImGui::PopFontRole();

        // Right-align the segmented [Magic Squares | Ground Operations] toggle
        const char *lblLeft = _("Magic Squares");
        const char *lblRight = _("Ground Operations");
        const float segPad = ImGui::GetStyle().FramePadding.x * 2.0f + 8.0f * zoom;
        const float toggleEstW =
            ImGui::CalcTextSize(lblLeft).x + ImGui::CalcTextSize(lblRight).x + segPad * 2.0f + 4.0f;
        const float rightAlignX =
            ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - toggleEstW;
        ImGui::SameLine();
        if (rightAlignX > ImGui::GetCursorPosX()) {
          ImGui::SetCursorPosX(rightAlignX);
        }
        drawInterfaceModeToggle("##pushback_interface_master");

        ImGui::Separator();
        ImGui::PushFontRole(ImGui::ImFontRole::Bold);
        ImGui::TextUnformatted(curLegacy ? _("Magic Squares options")
                                         : _("Ground Operations options"));
        ImGui::PopFontRole();

        if (!curLegacy) {
          // Ground Operations mode: 2-row table + 1 toggle (matches Magic Squares height identically)
          const char *click_volume_tip = _(
              "Ground Operations button clicks only. 0% mutes clicks.\n"
              "Changes apply immediately; use Save preferences to keep them.\n"
              "Release the slider (or scroll) to preview the selected volume.");
          if (ImGui::BeginTable("##gops_master_sub", 2,
                                ImGuiTableFlags_SizingStretchProp,
                                ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
            setupTwoColTable(0.42f);

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            LabelWithTooltip(_("Interface size"), _(ground_ops_ui_size_tooltip));
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (comboList(&ground_ops_ui_size_list,
                          _(ground_ops_ui_size_tooltip), kGroundOpsSizeTips)) {
              ground_ops_ui_size = ground_ops_ui_size_list.selected;
              conf_set_i(bp_conf, "ground_ops_ui_size", ground_ops_ui_size);
              ground_ops_ui_set_size(
                  static_cast<ground_ops_ui_size_t>(ground_ops_ui_size));
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            LabelWithTooltip(_("Button click volume"), click_volume_tip);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            float click_percent =
                static_cast<float>(bp_ui_click_get_volume() * 100.0);
            bool click_changed = ImGui::MouseWheelSliderWithReset(
                "##ground_ops_click_volume", &click_percent, 35.0f, 0.0f, 100.0f,
                "%.0f %%", ImGuiSliderFlags_AlwaysClamp, 5.0f);
            if (click_changed) {
              bp_ui_click_set_volume(click_percent / 100.0);
            }
            if (ImGui::IsItemDeactivatedAfterEdit() ||
                (click_changed && !ImGui::IsItemActive())) {
              bp_ui_click_play();
            }
            Tooltip(click_volume_tip);

            ImGui::EndTable();
          }

          const std::string autoExpLabel =
              std::string(_("Auto-expand for pilot actions")) +
              "##ground_ops_auto_expand_actions";
          if (ToggleWithTooltip(autoExpLabel.c_str(), &auto_expand_actions,
                                _(ground_ops_auto_expand_tooltip))) {
            (void)conf_set_b(bp_conf, "ground_ops_auto_expand_actions",
                             auto_expand_actions);
            ground_ops_ui_set_auto_expand_actions(auto_expand_actions);
          }
        } else {
          // Magic Squares mode: 2-row table + 1 toggle
          if (ImGui::BeginTable("##legacy_master_sub", 2,
                                ImGuiTableFlags_SizingStretchProp,
                                ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
            setupTwoColTable(0.56f);

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            LabelWithTooltip(_("Hide magic squares (global)"),
                             _(hide_magic_squares_tooltip));
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (comboList(&hide_magic_squares_global_list,
                          _(hide_magic_squares_tooltip),
                          kHideMagicGlobalTips)) {
              (void)conf_set_i(bp_conf, "hide_magic_squares_global",
                               hide_magic_squares_global_list.selected);
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            LabelWithTooltip(_("Magic squares position (this aircraft)"),
                             _(magic_squares_height_tooltip));
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::MouseWheelSliderWithReset("##magic_position_master",
                                                 &magic_squares_height, 50, 20,
                                                 80, "%d %%",
                                                 ImGuiSliderFlags_AlwaysClamp,
                                                 5.0f)) {
              conf_set_i_per_acf((char *)"magic_squares_height",
                                 magic_squares_height);
              bp_request_legacy_magic_squares_reposition();
            }
            Tooltip(_(magic_squares_height_tooltip));

            ImGui::EndTable();
          }

          const std::string hideAcfLabel =
              std::string(_("Hide magic squares (this aircraft)")) +
              "##hide_magic_squares_master";
          if (ToggleWithTooltip(hideAcfLabel.c_str(), &hide_magic_squares,
                                _(hide_magic_squares_tooltip))) {
            conf_set_b_per_acf((char *)"hide_magic_squares",
                               hide_magic_squares);
          }
        }
      }
      ImGui::EndChild();
      ImGui::PopStyleVar(2);
    }

    ImGui::EndTable();
  }

  ImGui::Dummy(ImVec2(0.0f, footerTextGap));

  CenterText(COPYRIGHT_TITLE);
  CenterText(_(COPYRIGHT1));
  if (for_credit > 4) {
    CenterText("Thanks and Credit to slgoldberg for better pushing me :)");
  } else {
    CenterText(_(COPYRIGHT2));
    if (ImGui::IsItemHovered()) {
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        for_credit++;
      }
    }
  }

  {
    const char *hintStr = _(TOOLTIP_HINT);
    const float bottomRowY = ImGui::GetCursorPosY();
    // Compute exact ImGeeBadge dimensions up front (matching widgets/imgui_imgee_badge.h)
    // so both Frame 1 and live zoom changes land at the exact pixel with zero 1-frame snap.
    float estBadgeW = 0.0f;
    float estBadgeH = 0.0f;
    {
      ImGui::ImGeeBadgeDetail::ScopedAttributionFontScale badgeScope(0.88f);
      const ImVec2 tsz = ImGui::CalcTextSize("Made with ImGee", nullptr, true);
      const float px = std::round((std::max)(6.0f, tsz.y * 0.55f));
      const float py = std::round((std::max)(2.0f, tsz.y * 0.24f));
      const float isz = std::round((std::max)(10.0f, tsz.y * 0.96f));
      const float igap = std::round((std::max)(4.0f, tsz.y * 0.36f));
      estBadgeW = std::ceil(px * 2.0f + isz + igap + tsz.x);
      estBadgeH = std::ceil(py * 2.0f + (std::max)(tsz.y, isz));
    }
    const float rightX = ImGui::GetWindowContentRegionMax().x - estBadgeW;
    const float hintW = ImGui::CalcTextSize(hintStr).x;
    const float naturalCenterX = (ImGui::GetWindowWidth() - hintW) * 0.5f;
    const float safeX = (naturalCenterX + hintW + 10.0f > rightX)
                            ? (std::max)(ImGui::GetStyle().WindowPadding.x,
                                         rightX - 10.0f - hintW)
                            : naturalCenterX;
    ImGui::SetCursorPosX(safeX);
    ImGui::TextUnformatted(hintStr);
    if (rightX > ImGui::GetWindowWidth() * 0.50f) {
      const float textH = ImGui::GetTextLineHeight();
      const float badgeOffsetY = std::floor((textH - estBadgeH) * 0.5f);
      ImGui::SetCursorPos(ImVec2(rightX, bottomRowY + badgeOffsetY));
      ImGui::ImGeeBadge("##bpb_imgee_badge");
      const ImVec2 bsz = ImGui::GetItemRectSize();
      mImGeeBadgeW = bsz.x;
      mImGeeBadgeH = bsz.y;
    }
  }

  ImGui::PopStyleVar(3);
}

void SettingsWindow::SaveConfig(void) {
  // Recheck at the write boundary, not only when drawing the button.
  if (!preferences_save_allowed(save_disabled))
    return;
  bp_ui_prefs_save_if_dirty();
  SetVisible(B_FALSE);
  (void)conf_set_b(bp_conf, "legacy_route_recall", legacy_routes);
  (void)conf_set_b(bp_conf, "fast_ground_handling", fast_ground_handling);
  conf_set_d(bp_conf, "pushback_time_factor",
             bp_pushback_speed_choice(pushback_speed_selection));
  (void)bp_conf_save();
  set_pref_widget_status(B_FALSE);
  bp_sched_reload();
}

SettingsWindow *setup_window = nullptr;

static bool_t migrate_classic_preferences(void) {
  bool_t classic = B_FALSE, value;
  int mode;

  if (!conf_get_b(bp_conf, "classic_mode", &classic) || !classic)
    return B_FALSE;

  /* Existing explicit choices win over the retired Classic preset. */
  if (!conf_get_i(bp_conf, BP_INTERFACE_MODE_CONFIG_KEY, &mode))
    conf_set_i(bp_conf, BP_INTERFACE_MODE_CONFIG_KEY,
               BP_INTERFACE_MODE_LEGACY_MAGIC_SQUARES);
  if (!conf_get_b(bp_conf, "disco_when_done", &value))
    conf_set_b(bp_conf, "disco_when_done", B_TRUE);
  if (!conf_get_b(bp_conf, "display_marshaller", &value))
    conf_set_b(bp_conf, "display_marshaller", B_FALSE);
  if (!conf_get_b(bp_conf, "legacy_route_recall", &value))
    conf_set_b(bp_conf, "legacy_route_recall", B_TRUE);
  conf_set_b(bp_conf, "classic_mode", B_FALSE);
  return B_TRUE;
}

bool_t bp_conf_init(void) {
  char *path;
  FILE *fp;

  ASSERT(!inited);

  path = mkpathname(CONF_DIRS, CONF_FILENAME, NULL);
  fp = fopen(path, "rb");
  if (fp != NULL) {
    int errline;

    bp_conf = conf_read(fp, &errline);
    if (bp_conf == NULL) {
      logMsg(BP_ERROR_LOG "error parsing configuration %s: syntax error "
                          "on line %d.",
             path, errline);
      fclose(fp);
      free(path);
      return (B_FALSE);
    }
    fclose(fp);
  } else {
    bp_conf = conf_create_empty();
  }
  free(path);

  if (migrate_classic_preferences() && !bp_conf_save())
    logMsg(BP_ERROR_LOG "Unable to persist migrated Classic preferences");

  inited = B_TRUE;

  fdr_find(&drs.fov_h_deg, "sim/graphics/view/field_of_view_horizontal_deg");
  fdr_find(&drs.fov_h_ratio,
           "sim/graphics/view/field_of_view_horizontal_ratio");
  fdr_find(&drs.fov_roll, "sim/graphics/view/field_of_view_roll_deg");
  fdr_find(&drs.fov_v_deg, "sim/graphics/view/field_of_view_vertical_deg");
  if (bp_xp_ver >= 12000) { // these one only exists in Xp12
    fdr_find(&drs.fov_v_ratio,
             "sim/graphics/view/field_of_view_vertical_ratio");
    fdr_find(&drs.ui_scale, "sim/graphics/misc/user_interface_scale");
  }

  fetchGitVersion();
  return (B_TRUE);
}

bool_t bp_legacy_routes(void) {
  bool_t enabled = B_FALSE;
  if (bp_conf != NULL)
    (void)conf_get_b(bp_conf, "legacy_route_recall", &enabled);
  return enabled;
}

bool_t bp_fast_ground_handling(void) {
  bool_t enabled = B_FALSE;
  if (bp_conf != NULL)
    (void)conf_get_b(bp_conf, "fast_ground_handling", &enabled);
  return enabled;
}

double bp_pushback_speed_factor(void) {
  const char *value = NULL;
  char *end;
  if (bp_conf == NULL || !conf_get_str(bp_conf, "pushback_time_factor", &value))
    return 1.0;
  const double factor = strtod(value, &end);
  if (end == value)
    return 1.0;
  while (isspace((unsigned char)*end))
    end++;
  if (*end != '\0')
    return 1.0;
  return bp_pushback_speed_normalize(factor);
}

bool_t bp_conf_save(void) {
  char *path = mkpathname(CONF_DIRS, NULL);
  bool_t res = B_FALSE;
  FILE *fp;
  bool_t isdir;

  if ((!file_exists(path, &isdir) || !isdir) &&
      !create_directory_recursive(path)) {
    logMsg(BP_ERROR_LOG "error writing configuration: "
                        "can't create parent directory %s",
           path);
    free(path);
    return (B_FALSE);
  }
  free(path);

  path = mkpathname(CONF_DIRS, CONF_FILENAME, NULL);
  fp = fopen(path, "wb");

  if (fp != NULL) {
    if (conf_write(bp_conf, fp)) {
      logMsg(BP_INFO_LOG "Write config file %s", path);
      res = B_TRUE;
    } else {
      logMsg(BP_ERROR_LOG "Error writing configuration %s: %s", path,
             strerror(errno));
    }
    fclose(fp);
  }

  free(path);

  return (res);
}

void destroy_setup_window(void) {
  if (setup_window != nullptr) {
    delete setup_window;
    setup_window = nullptr;
  }
}

void bp_conf_fini(void) {
  if (!inited)
    return;

  destroy_setup_window();
  msg_preview_fini();
  bp_ui_prefs_fini();
  conf_free(bp_conf);
  bp_conf = NULL;

  pop_fov_values();

  inited = B_FALSE;
}

void bp_conf_set_save_enabled(bool_t flag) {
  ASSERT(inited);
  if (setup_window) {
    setup_window->save_disabled = !flag;
  }
}

void key_sanity(char *key) {
  int i;
  for (i = 0; key[i] != '\0'; i++) {
    if ((key[i] == ' ') || (key[i] == '.')) {
      key[i] = '_';
    }
  }
}

bool_t conf_get_b_per_acf(char *my_key, bool_t *value) {
  char my_acf[512], my_path[512];
  bool_t per_aircraft_is_global = B_FALSE;
  (void)conf_get_b(bp_conf, "per_aircraft_is_global", &per_aircraft_is_global);
  XPLMGetNthAircraftModel(0, my_acf, my_path);
  if (per_aircraft_is_global || (strlen(my_acf) == 0)) {
    // if per_aircraft_is_global , the setting is read as global setting
    // if not aircraft found (should never happened), try the generic key
    return conf_get_b(bp_conf, my_key, value);
  } else {
    int l;
    bool_t result;
    char *key;
    l = snprintf(NULL, 0, "%s_%s", my_key, my_acf);
    key = (char *)safe_malloc(l + 1);
    snprintf(key, l + 1, "%s_%s", my_key, my_acf);
    key_sanity(key);
    result = conf_get_b(bp_conf, key, value);
    if (!result) {
      // if not found per aircraft, try the generic key
      result = conf_get_b(bp_conf, my_key, value);
    }
    free(key);
    return result;
  }
}

void conf_set_b_per_acf(char *my_key, bool_t value) {
  char my_acf[512], my_path[512];
  bool_t per_aircraft_is_global = B_FALSE;
  (void)conf_get_b(bp_conf, "per_aircraft_is_global", &per_aircraft_is_global);
  XPLMGetNthAircraftModel(0, my_acf, my_path);
  if (per_aircraft_is_global || (strlen(my_acf) == 0)) {
    // if per_aircraft_is_global , the setting is written as global
    // setting if not aircraft found (should never happened), try the
    // generic key
    (void)conf_set_b(bp_conf, my_key, value);
  } else {
    int l;
    char *key;
    l = snprintf(NULL, 0, "%s_%s", my_key, my_acf);
    key = (char *)safe_malloc(l + 1);
    snprintf(key, l + 1, "%s_%s", my_key, my_acf);
    key_sanity(key);
    (void)conf_set_b(bp_conf, key, value);
    free(key);
  }
}

bool_t conf_get_i_per_acf(char *my_key, int *value) {
  char my_acf[512], my_path[512];
  bool_t per_aircraft_is_global = B_FALSE;
  (void)conf_get_b(bp_conf, "per_aircraft_is_global", &per_aircraft_is_global);
  XPLMGetNthAircraftModel(0, my_acf, my_path);
  if (per_aircraft_is_global || (strlen(my_acf) == 0)) {
    // if per_aircraft_is_global , the setting is written as global
    // setting if not aircraft found (should never happened), try the
    // generic key
    return conf_get_i(bp_conf, my_key, value);
  } else {
    int l;
    bool_t result;
    char *key;
    l = snprintf(NULL, 0, "%s_%s", my_key, my_acf);
    key = (char *)safe_malloc(l + 1);
    snprintf(key, l + 1, "%s_%s", my_key, my_acf);
    key_sanity(key);
    result = conf_get_i(bp_conf, key, value);
    if (!result) {
      // if not found per aircraft, try the generic key
      result = conf_get_i(bp_conf, my_key, value);
    }
    free(key);
    return result;
  }
}

void conf_set_i_per_acf(char *my_key, int value) {
  char my_acf[512], my_path[512];
  bool_t per_aircraft_is_global = B_FALSE;
  (void)conf_get_b(bp_conf, "per_aircraft_is_global", &per_aircraft_is_global);
  XPLMGetNthAircraftModel(0, my_acf, my_path);
  if (per_aircraft_is_global || (strlen(my_acf) == 0)) {
    // if per_aircraft_is_global , the setting is written as global
    // setting if not aircraft found (should never happened), try the
    // generic key
    (void)conf_set_i(bp_conf, my_key, value);
  } else {
    int l;
    char *key;
    l = snprintf(NULL, 0, "%s_%s", my_key, my_acf);
    key = (char *)safe_malloc(l + 1);
    snprintf(key, l + 1, "%s_%s", my_key, my_acf);
    key_sanity(key);
    (void)conf_set_i(bp_conf, key, value);
    free(key);
  }
}

bool_t conf_get_str_per_acf(char *my_key, char **value) {
  char my_acf[512], my_path[512];
  bool_t per_aircraft_is_global = B_FALSE;
  (void)conf_get_b(bp_conf, "per_aircraft_is_global", &per_aircraft_is_global);
  XPLMGetNthAircraftModel(0, my_acf, my_path);
  if (per_aircraft_is_global || (strlen(my_acf) == 0)) {
    // if per_aircraft_is_global , the setting is written as global
    // setting if not aircraft found (should never happened), try the
    // generic key
    return conf_get_str(bp_conf, my_key, (const char **)value);
  } else {
    int l;
    bool_t result;
    char *key;
    l = snprintf(NULL, 0, "%s_%s", my_key, my_acf);
    key = (char *)safe_malloc(l + 1);
    snprintf(key, l + 1, "%s_%s", my_key, my_acf);
    key_sanity(key);
    result = conf_get_str(bp_conf, key, (const char **)value);
    if (!result) {
      // if not found per aircraft, try the generic key
      result = conf_get_str(bp_conf, my_key, (const char **)value);
    }
    free(key);
    return result;
  }
}

void conf_set_str_per_acf(char *my_key, char *value) {
  char my_acf[512], my_path[512];
  bool_t per_aircraft_is_global = B_FALSE;
  (void)conf_get_b(bp_conf, "per_aircraft_is_global", &per_aircraft_is_global);
  XPLMGetNthAircraftModel(0, my_acf, my_path);
  if (per_aircraft_is_global || (strlen(my_acf) == 0)) {
    // if per_aircraft_is_global , the setting is written as global
    // setting if not aircraft found (should never happened), try the
    // generic key
    (void)conf_set_str(bp_conf, my_key, value);
  } else {
    int l;
    char *key;
    l = snprintf(NULL, 0, "%s_%s", my_key, my_acf);
    key = (char *)safe_malloc(l + 1);
    snprintf(key, l + 1, "%s_%s", my_key, my_acf);
    key_sanity(key);
    (void)conf_set_str(bp_conf, key, value);
    free(key);
  }
}

// Save the fov values ratio,angle
// they need to be changed during the planner
void push_reset_fov_values(void) {
  if (!fov_values.planner_running) {
    fov_t new_values = {0};
    get_fov_values_impl(&fov_values);
    fov_values.planner_running = B_TRUE;
    set_fov_values_impl(&new_values);
  }
}

void get_fov_values_impl(fov_t *values) {
  values->fov_h_deg = dr_getf(&drs.fov_h_deg);
  values->fov_h_ratio = dr_getf(&drs.fov_h_ratio);
  values->fov_roll = dr_getf(&drs.fov_roll);
  values->fov_v_deg = dr_getf(&drs.fov_v_deg);
  if (bp_xp_ver >= 12000) // this one only exists in Xp12
    values->fov_v_ratio = dr_getf(&drs.fov_v_ratio);
}

void pop_fov_values(void) {
  if (fov_values.planner_running) {
    set_fov_values_impl(&fov_values);
    fov_values.planner_running = B_FALSE;
  }
}

void set_fov_values_impl(fov_t *values) {
  dr_setf(&drs.fov_h_deg, values->fov_h_deg);
  dr_setf(&drs.fov_h_ratio, values->fov_h_ratio);
  dr_setf(&drs.fov_roll, values->fov_roll);
  dr_setf(&drs.fov_v_deg, values->fov_v_deg);
  if (bp_xp_ver >= 12000) // this one only exists in Xp12
    dr_setf(&drs.fov_v_ratio, values->fov_v_ratio);
}

#define BUFFER_SIZE 1024

int get_ui_monitor_from_pref(void) {
  char *path = mkpathname(CONF_DIRS, XP_PREF_WINDOWS, NULL);
  const char *key = "monitor/0/m_monitor";
  int monit_id = 0;
  FILE *fp = fopen(path, "rb");
  char line[BUFFER_SIZE];
  int line_num;

  UNUSED(line_num);

  if (fp != NULL) {
    while (fgets(line, BUFFER_SIZE, fp) != NULL) { // fgets reads a line
      char *search = strstr(line, key);
      if (search != NULL) {
        monit_id = atoi(search + strlen(key));
        logMsg(BP_INFO_LOG "monit id %d found in the prf file", monit_id);
        break;
      }
    }
    fclose(fp);
  }

  free(path);
  return monit_id;
}

static size_t wrCallback(void *data, size_t size, size_t nmemb, void *clientp) {
  size_t realsize = size * nmemb;
  struct curl_memory *mem = (struct curl_memory *)clientp;

  char *ptr = (char *)realloc(mem->response, mem->size + realsize + 1);
  if (!ptr)
    return 0; /* out of memory! */

  mem->response = ptr;
  memcpy(&(mem->response[mem->size]), data, realsize);
  mem->size += realsize;
  mem->response[mem->size] = 0;

  return realsize;
}

void parse_response(char *response, char *parsed) {
  char *firstpos = NULL;
  char *lastpos = NULL;
  size_t tag_length;

  memset(parsed, '\0', MAX_VERSION_BF_SIZE);

  firstpos = strstr(response, "tag_name");
  if (firstpos == NULL) {
    goto in_error;
  }
  firstpos = strstr(firstpos, "\"") + 1;
  if (firstpos == NULL) {
    goto in_error;
  }
  firstpos = strstr(firstpos, "\"") + 1;
  if (firstpos == NULL) {
    goto in_error;
  }
  lastpos = strstr(firstpos, "\"");
  if (lastpos == NULL) {
    goto in_error;
  }

  tag_length = lastpos - firstpos;

  if ((tag_length > (MAX_VERSION_BF_SIZE - 1)) || (tag_length <= 0)) {
    logMsg(BP_INFO_LOG "Response len %d over buffer len size %d.. skipping",
           (int)tag_length, MAX_VERSION_BF_SIZE - 1);
    goto in_error;
  }

  memcpy(parsed, firstpos, tag_length);
  return;

in_error:
  logMsg(BP_ERROR_LOG "Unable to parse git json response;");
  return;
}

void fetchGitVersion(void) {
  CURL *curl_handle;
  CURLcode res;
  gitHubVersion.new_version_available = B_FALSE;
  struct curl_memory response = {0};

  curl_global_init(CURL_GLOBAL_ALL);

  /* init the curl session */
  curl_handle = curl_easy_init();

  if (curl_handle) {
    struct curl_slist *chunk = NULL;

    chunk = curl_slist_append(chunk, "Accept: application/vnd.github+json");
    chunk = curl_slist_append(chunk, "X-GitHub-Api-Version: 2022-11-28");
    curl_easy_setopt(curl_handle, CURLOPT_HTTPHEADER, chunk);

    curl_easy_setopt(curl_handle, CURLOPT_URL, GITURL);
    curl_easy_setopt(curl_handle, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(curl_handle, CURLOPT_WRITEFUNCTION, wrCallback);
    curl_easy_setopt(curl_handle, CURLOPT_WRITEDATA, (void *)&response);

    curl_easy_setopt(curl_handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl_handle, CURLOPT_TIMEOUT, DL_TIMEOUT);

    curl_easy_setopt(curl_handle, CURLOPT_SSL_VERIFYPEER,
                     0L); // avoid SSL issue on Windows

    curl_easy_setopt(curl_handle, CURLOPT_USERAGENT, "curl/8.3.0");

    res = curl_easy_perform(curl_handle);

    /* check for errors */
    if (res != CURLE_OK) {
      logMsg(BP_ERROR_LOG "curl_easy_perform() failed: %s.. skipping",
             curl_easy_strerror(res));
    } else {
      parse_response(response.response, gitHubVersion.version);
      gitHubVersion.new_version_available =
          (strcmp(gitHubVersion.version, BP_PLUGIN_VERSION) != 0);
      logMsg(BP_INFO_LOG "current version %s / new available version %s "
                         "/ update available %s",
             BP_PLUGIN_VERSION, gitHubVersion.version,
             gitHubVersion.new_version_available ? "true" : "false");
    }

    free(response.response);

    /* cleanup curl stuff */
    curl_easy_cleanup(curl_handle);
    curl_slist_free_all(chunk);

    /* we are done with libcurl, so clean it up */
    curl_global_cleanup();
  }
}

char *getPluginUpdateStatus(void) {
  return (gitHubVersion.new_version_available ? gitHubVersion.version : NULL);
}

void inMonitorBoundsCallback(int inMonitorIndex, int inLeftBx, int inTopBx,
                             int inRightBx, int inBottomBx, void *inRefcon) {
  UNUSED(inRefcon);

  monitor_def.monitor_count++;
  if (!monitor_def.monitor_found &&
      ((monitor_def.monitor_count == 1) ||
       (inMonitorIndex == monitor_def.monitor_requested))) {
    // we are taking the first one and then if found the one requested
    monitor_def.x_origin = inLeftBx;
    monitor_def.y_origin = inBottomBx;
    monitor_def.h = inTopBx - inBottomBx;
    monitor_def.w = inRightBx - inLeftBx;
    monitor_def.monitor_id = inMonitorIndex;
    if (inMonitorIndex == monitor_def.monitor_requested) {
      monitor_def.monitor_found = B_TRUE;
    }
  }
}

void initMonitorOrigin(void) {
  int monitor_id = -1;
  int magic_squares_height = 50;

  (void)conf_get_i(bp_conf, "monitor_id", &monitor_id);
  (void)conf_get_i_per_acf((char *)"magic_squares_height",
                           &magic_squares_height);

  if (monitor_id == -1) {
    monitor_id = get_ui_monitor_from_pref();
    logMsg(BP_INFO_LOG
           "Automatic UI monitor search: id #%d found as UI monitor",
           monitor_id);
  } else {
    logMsg(BP_INFO_LOG "From pref file, id #%d is the UI monitor", monitor_id);
  }

  monitor_def.monitor_found = B_FALSE; // 'clear' the found flag
  monitor_def.monitor_count = 0;
  monitor_def.monitor_requested = monitor_id; // We are looking for this id

  monitor_def.x_origin = 0;
  monitor_def.y_origin = 0;
  XPLMGetScreenSize(&monitor_def.w, &monitor_def.h);
  logMsg(BP_INFO_LOG "current monitor with  x %d y %d h %d w %d",
         monitor_def.x_origin, monitor_def.y_origin, monitor_def.h,
         monitor_def.w);
  XPLMGetAllMonitorBoundsGlobal(inMonitorBoundsCallback, NULL);
  logMsg(BP_INFO_LOG "Searching all monitors");
  logMsg(BP_INFO_LOG "%d monitor(s) found. id #%d requested / id #%d found",
         monitor_def.monitor_count, monitor_def.monitor_requested,
         monitor_def.monitor_id);
  logMsg(BP_INFO_LOG "id #%d found with  x %d y %d h %d w %d",
         monitor_def.monitor_id, monitor_def.x_origin, monitor_def.y_origin,
         monitor_def.h, monitor_def.w);

  monitor_def.magic_squares_height =
      (int)(monitor_def.h * magic_squares_height / 100);
}

void bp_conf_open() {
  if (!bp_ui_runtime_init())
    return;

  destroy_setup_window();
  setup_window = new SettingsWindow();
  setup_window->SetVisible(B_TRUE);
  set_pref_widget_status(B_TRUE);
}

void cfg_cleanup() {
  destroy_setup_window();
  bp_ui_runtime_cleanup();
}
