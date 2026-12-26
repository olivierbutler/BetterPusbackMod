/*
 * CDDL HEADER START
 *
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the text of the CDDL is also available via the
 * Internet at http://www.illumos.org/license/CDDL.
 *
 * CDDL HEADER END
 */

#include "user_guide_window.h"

#include "cfg.h"
#include "ui_runtime.h"
#include "xp_img_window.h"
#include "xplane.h"

#include "ImgWindow/contrib/ImgDocWindow.h"

#include <acfutils/conf.h>
#include <acfutils/log.h>

#include <algorithm>
#include <string>

namespace {

static XPLMMenuID g_doc_menu = nullptr;
static int g_doc_menu_item = -1;

static void sync_doc_menu_check(bool visible) {
    if (g_doc_menu != nullptr && g_doc_menu_item >= 0) {
        XPLMCheckMenuItem(g_doc_menu, g_doc_menu_item,
                          visible ? xplm_Menu_Checked : xplm_Menu_Unchecked);
    }
}

class BpUserGuideWindow final : public ImgDocWindow {
public:
    BpUserGuideWindow()
        : ImgDocWindow("BetterPushback User Guide", 760, 660) {
        SetFallbackMarkdown(
            "# BetterPushback User Guide\n\n"
            "> [!WARNING]\n"
            "> `USER_GUIDE.md` was not found in the BetterPushback plugin folder.\n\n"
            "Make sure the complete release `BetterPushback` folder (including "
            "`USER_GUIDE.md` and `BetterPushback_User_Guide.pdf`) is installed under "
            "`X-Plane/Resources/plugins/BetterPushback/`.\n");
        LoadMarkdownFile("USER_GUIDE.md");
        SetCompanionPdfPath("BetterPushback_User_Guide.pdf");
        SetAutoReloadOnDiskChange(true);

        // Never trap X-Plane simulator hotkeys on passive clicks inside the guide.
        SetCaptureKeyboardOnMouseFocus(false);
        auto &cfg = GetViewerConfig();
        cfg.showSearchButton = true;
        cfg.enableSearchShortcut = false;

        // Clear visual hierarchy: H1/H2 underlined, H3/H4 clean bold subheaders without rules.
        if (const ImGui::MarkdownConfig *defMd = ImGui::GetDefaultMarkdownConfig()) {
            mMdConfig = *defMd;
        }
        mMdConfig.headingFormats[0].separator   = true;
        mMdConfig.headingFormats[0].scale       = 1.80f;
        mMdConfig.headingFormats[0].spaceBefore = 2.0f;
        mMdConfig.headingFormats[0].spaceAfter  = 4.0f;

        mMdConfig.headingFormats[1].separator   = true;
        mMdConfig.headingFormats[1].scale       = 1.36f;
        mMdConfig.headingFormats[1].spaceBefore = 10.0f;
        mMdConfig.headingFormats[1].spaceAfter  = 4.0f;

        mMdConfig.headingFormats[2].separator   = false;
        mMdConfig.headingFormats[2].scale       = 1.12f;
        mMdConfig.headingFormats[2].spaceBefore = 6.0f;
        mMdConfig.headingFormats[2].spaceAfter  = 1.0f;

        mMdConfig.headingFormats[3].separator   = false;
        mMdConfig.headingFormats[3].scale       = 1.02f;
        mMdConfig.headingFormats[3].spaceBefore = 4.0f;
        mMdConfig.headingFormats[3].spaceAfter  = 0.0f;
        cfg.markdownConfig = &mMdConfig;

        loadPrefs();
    }

    void SavePrefs() const {
        if (bp_conf == nullptr)
            return;
        conf_set_d(bp_conf, "doc_viewer_zoom",
                   static_cast<double>(GetZoom()));
        conf_set_i(bp_conf, "doc_viewer_theme", GetTheme());
        conf_set_b(bp_conf, "doc_viewer_glass",
                   GetTransparentHud() ? B_TRUE : B_FALSE);
        conf_set_d(bp_conf, "doc_viewer_opacity",
                   static_cast<double>(GetWindowOpacity()));
        conf_set_b(bp_conf, "doc_viewer_cursors",
                   GetViewerState().dynamic_cursors_enabled ? B_TRUE : B_FALSE);
        (void)bp_conf_save();
    }

protected:
    void onDocumentClosed() override {
        sync_doc_menu_check(false);
        SavePrefs();
    }

    void onDocumentZoomChanged(float /*oldZoom*/, float /*newZoom*/) override {
        SavePrefs();
    }

    void onDocumentThemeChanged(int /*themeIndex*/, bool /*transparentHud*/,
                                float /*opacity*/) override {
        SavePrefs();
    }

private:
    ImGui::MarkdownConfig mMdConfig;

    void loadPrefs() {
        double zoom = 1.0;
        int theme = static_cast<int>(ImGui::DocumentViewerTheme_Charcoal);
        bool_t glass = B_TRUE;
        double opacity = 0.92;
        bool_t cursors = B_TRUE;

        if (bp_conf != nullptr) {
            (void)conf_get_d(bp_conf, "doc_viewer_zoom", &zoom);
            (void)conf_get_i(bp_conf, "doc_viewer_theme", &theme);
            (void)conf_get_b(bp_conf, "doc_viewer_glass", &glass);
            (void)conf_get_d(bp_conf, "doc_viewer_opacity", &opacity);
            (void)conf_get_b(bp_conf, "doc_viewer_cursors", &cursors);
        }

        SetTransparentHud(glass != B_FALSE);
        SetWindowOpacity(
            static_cast<float>(std::clamp(opacity, 0.15, 1.0)));
        SetTheme(theme);
        SetZoom(static_cast<float>(std::clamp(zoom, 0.50, 2.50)), true);
        GetViewerState().dynamic_cursors_enabled = (cursors != B_FALSE);
        SetImgCursorHandling(cursors != B_FALSE);
    }
};

static BpUserGuideWindow *g_user_guide_win = nullptr;

static bool ensure_user_guide_window() {
    if (g_user_guide_win != nullptr)
        return true;
    if (!bp_ui_runtime_init())
        return false;
    g_user_guide_win = new BpUserGuideWindow();
    return true;
}

} // namespace

extern "C" void bp_user_guide_open(void) {
    if (!ensure_user_guide_window())
        return;
    g_user_guide_win->SetVisible(true);
    g_user_guide_win->BringWindowToFront();
    sync_doc_menu_check(true);
}

extern "C" void bp_user_guide_open_anchor(const char *anchor) {
    bp_user_guide_open();
    if (g_user_guide_win != nullptr && anchor != nullptr && anchor[0] != '\0') {
        g_user_guide_win->JumpToAnchor(anchor);
    }
}

extern "C" void bp_user_guide_toggle(void) {
    if (g_user_guide_win != nullptr && g_user_guide_win->GetVisible()) {
        g_user_guide_win->SetVisible(false);
        g_user_guide_win->SavePrefs();
        sync_doc_menu_check(false);
        return;
    }
    bp_user_guide_open();
}

extern "C" bool_t bp_user_guide_is_visible(void) {
    return (g_user_guide_win != nullptr && g_user_guide_win->GetVisible())
               ? B_TRUE
               : B_FALSE;
}

extern "C" void bp_user_guide_set_menu(XPLMMenuID menu, int item_idx) {
    g_doc_menu = menu;
    g_doc_menu_item = item_idx;
    sync_doc_menu_check(bp_user_guide_is_visible() != B_FALSE);
}

extern "C" void bp_user_guide_fini(void) {
    g_doc_menu = nullptr;
    g_doc_menu_item = -1;
    if (g_user_guide_win != nullptr) {
        delete g_user_guide_win;
        g_user_guide_win = nullptr;
    }
}
