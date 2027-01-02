/*
 * Shared lifetime for the plugin's XPImgWindow/ImGui font resources.
 */

#include "xp_img_window.h"
#include "ui_runtime.h"
#include "xplane.h"

#include <acfutils/log.h>

static bool_t initialized = B_FALSE;

extern "C" bool_t
bp_ui_runtime_init(void)
{
    if (initialized)
        return (B_TRUE);
    if (!XPImgWindowInit()) {
        logMsg(BP_ERROR_LOG "Unable to initialize the shared UI runtime; "
            "classic BetterPushback commands remain available");
        return (B_FALSE);
    }
#if defined(IMGEE_USER_GUIDE_BRANDING_DEFINED)
    {
        ImGui::ImGeeUserGuideBranding branding;
        branding.product_name = "BetterPushback";
        branding.custom_section_md =
            "## BetterPushback Tips\n\n"
            "- **In-sim BetterPushback User Guide:** Open the dedicated **BetterPushback User Guide** "
            "anytime via **Plugins > Better Pushback > View Documentation > User Guide** or the "
            "**User Guide** button in Preferences.\n"
            "- **Preferences vs. Window Layout:** Moving, zooming, or theming the Preferences and "
            "User Guide windows saves automatically to `Output/preferences/BetterPushback-ui.prf` "
            "without saving unsaved plugin settings until you click **Save preferences**.\n"
            "- **Ground Crew Volume Preview:** Adjusting the **Ground crew audio volume** slider on "
            "Tab 1 plays a live voice sample at your chosen volume and language.";
        ImGui::SetImGeeUserGuideBranding(branding);
    }
#endif
    initialized = B_TRUE;
    logMsg(BP_INFO_LOG "Shared XPImgWindow UI runtime initialized");
    return (B_TRUE);
}

extern "C" void
bp_ui_runtime_cleanup(void)
{
    if (!initialized)
        return;
#if defined(IMGEE_USER_GUIDE_BRANDING_DEFINED)
    ImGui::ClearImGeeUserGuideBranding();
#endif
    XPImgWindowCleanup();
    initialized = B_FALSE;
    logMsg(BP_INFO_LOG "Shared XPImgWindow UI runtime cleaned up");
}

extern "C" bool_t
bp_ui_runtime_is_initialized(void)
{
    return (initialized);
}
