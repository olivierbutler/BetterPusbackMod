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
#include "ImgWindow/contrib/ImgWindowPrefs.h"

#include <acfutils/conf.h>
#include <acfutils/helpers.h>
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
            "> `Documentation/md/USER_GUIDE.md` was not found in the BetterPushback plugin folder.\n\n"
            "Make sure the complete release `BetterPushback` folder (including "
            "`Documentation/md/USER_GUIDE.md` and `Documentation/BetterPushback_User_Guide.pdf`) is installed under "
            "`X-Plane/Resources/plugins/BetterPushback/`.\n");
        {
            char *mdSubPath = mkpathname(bp_xpdir, bp_plugindir, "Documentation",
                                         "md", "USER_GUIDE.md", NULL);
            const bool hasMdSub = (mdSubPath != nullptr && file_exists(mdSubPath, nullptr));
            free(mdSubPath);

            char *docPath = mkpathname(bp_xpdir, bp_plugindir, "Documentation",
                                       "USER_GUIDE.md", NULL);
            const bool hasDocDir = (docPath != nullptr && file_exists(docPath, nullptr));
            free(docPath);

            const char *mdRel = hasMdSub
                                    ? "Documentation/md/USER_GUIDE.md"
                                    : (hasDocDir ? "Documentation/USER_GUIDE.md" : "USER_GUIDE.md");
            LoadMarkdownFile(mdRel);
            SetCompanionPdfPath((hasMdSub || hasDocDir)
                                    ? "Documentation/BetterPushback_User_Guide.pdf"
                                    : "BetterPushback_User_Guide.pdf");
        }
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

        // Default appearance (overridden if saved state exists in BetterPushback-ui.prf).
        SetTransparentHud(true);
        SetWindowOpacity(0.92f);
        SetTheme(static_cast<int>(ImGui::DocumentViewerTheme_Charcoal));

        // One-time migration from legacy BetterPushback.cfg into atomic BetterPushback-ui.prf
        // so moving/theming the User Guide never flushes unsaved Preferences edits.
        if (!bp_ui_prefs().HasKey("user_guide") && bp_conf != nullptr) {
            const char *saved = nullptr;
            if (conf_get_str(bp_conf, "doc_viewer_state", &saved) &&
                saved != nullptr && saved[0] != '\0') {
                bp_ui_prefs().SetRaw("user_guide", saved);
            }
        }
        bp_ui_prefs().Bind("user_guide", *this);

        // Persist geometry, zoom, theme, glass, opacity, cursors, and dock state
        // automatically into BetterPushback-ui.prf whenever the user adjusts the window.
        SetOnUserStateChangedCallback([this]() {
            bp_ui_prefs().MarkDirty();
            SavePrefs();
        });
    }

    ~BpUserGuideWindow() override {
        bp_ui_prefs().Unbind("user_guide");
        bp_ui_prefs_save_if_dirty();
    }

    void SavePrefs() const {
        bp_ui_prefs_save_if_dirty();
    }

protected:
    void onDocumentClosed() override {
        sync_doc_menu_check(false);
        SavePrefs();
    }

private:
    ImGui::MarkdownConfig mMdConfig;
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
