/*
 * Adapted from LiveTraffic's LTImgWindow
 * (c) 2018-2020 Birger Hoppe
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:\n
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.\n
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
*/

#include "xp_img_window.h"
#include "xplane.h"
#include <acfutils/log.h>

#define FATAL_COULD_NOT_LOAD_FONT "Could not load GUI font %s"
#define WARN_NOT_LOADED_ICON_FONT "Could not load icon font, icons will not be displayed properly"

namespace ImGui {
	/// width of a single-icon button
	static float gWidthIconBtn = NAN;

	// Get width of an icon button (calculate on first use)
	IMGUI_API float GetWidthIconBtn(bool _bWithSpacing) {
		if (std::isnan(gWidthIconBtn))
			gWidthIconBtn = CalcTextSize(ICON_FA_WINDOW_MAXIMIZE).x;
		if (_bWithSpacing)
			return gWidthIconBtn + ImGui::GetStyle().ItemSpacing.x;
		else
			return gWidthIconBtn;
	}

	// Helper for creating unique IDs
	IMGUI_API void PushID_formatted(const char* format, ...) {
		// format the variable string
		va_list args;
		char sz[500];
		va_start(args, format);
		vsnprintf(sz, sizeof(sz), format, args);
		va_end(args);
		// Call the actual push function
		PushID(sz);
	}

	// Outputs aligned text
	IMGUI_API void TextAligned(AlignTy _align, const std::string& s) {
		// Change cursor position so that text becomes aligned
		if (_align != IM_ALIGN_LEFT) {
			ImVec2 avail = GetContentRegionAvail();
			ImVec2 pos = GetCursorPos();
			const float txtWidth = CalcTextSize(s.c_str()).x;
			if (_align == IM_ALIGN_CENTER)
				pos.x += avail.x / 2.0f - txtWidth / 2.0f;
			else
				pos.x += avail.x - txtWidth - ImGui::GetStyle().ItemSpacing.x;
			SetCursorPos(pos);
		}
		// Output the text
		TextUnformatted(s.c_str());
	}

	// Small Button with on-hover popup helper text
	IMGUI_API bool SmallButtonTooltip(const char* label,
		const char* tip,
		ImU32 colFg,
		ImU32 colBg) {
		// Setup colors
		if (colFg != IM_COL32(1, 1, 1, 0))
			PushStyleColor(ImGuiCol_Text, colFg);
		if (colBg != IM_COL32(1, 1, 1, 0))
			PushStyleColor(ImGuiCol_Button, colBg);

		// do the button (and we _really_ using also x frame padding = 0)
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
		bool b = SmallButton(label);
		ImGui::PopStyleVar(2);

		// restore previous colors
		if (colBg != IM_COL32(1, 1, 1, 0))
			PopStyleColor();
		if (colFg != IM_COL32(1, 1, 1, 0))
			PopStyleColor();

		// do the tooltip (ImGee TimedTooltip)
		if (tip && tip[0] != '\0') {
			ImGui::TimedTooltip::Text("%s", tip);
		}

		// return if button pressed
		return b;
	}

	IMGUI_API bool ButtonTooltip(const char* label,
		const char* tip,
		ImU32 colFg,
		ImU32 colBg,
		const ImVec2& size) {
		// Setup colors
		if (colFg != IM_COL32(1, 1, 1, 0))
			PushStyleColor(ImGuiCol_Text, colFg);
		if (colBg != IM_COL32(1, 1, 1, 0))
			PushStyleColor(ImGuiCol_Button, colBg);

		// do the button
		bool b = Button(label, size);

		// restore previous colors
		if (colBg != IM_COL32(1, 1, 1, 0))
			PopStyleColor();
		if (colFg != IM_COL32(1, 1, 1, 0))
			PopStyleColor();

		// do the tooltip (ImGee TimedTooltip)
		if (tip && tip[0] != '\0') {
			ImGui::TimedTooltip::Text("%s", tip);
		}

		// return if button pressed
		return b;
	}
}

XPImgWindow::XPImgWindow(WndMode _mode, WndStyle _style, WndRect _initPos) :
	ImgWindow(_initPos.left(), _initPos.top(),
		_initPos.right(), _initPos.bottom(),
		toDeco(_style), toLayer(_style), true),
	wndStyle(_style),
	rectFloat(_initPos),
	mIsVREnabled("sim/graphics/VR/enabled") {
	// Disable reading/writing of "imgui.ini"
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr;

	// Create a flight loop id, but don't schedule it yet
	XPLMCreateFlightLoop_t flDef = {
		sizeof(flDef),                              // structSize
		xplm_FlightLoop_Phase_BeforeFlightModel,    // phase
		cbChangeWndMode,                               // callbackFunc
		(void*)this,                                // refcon
	};
	flChangeWndMode = XPLMCreateFlightLoop(&flDef);

	// Safeguard position a bit against "out of view" positions
	if (_initPos.left() > 0 || _initPos.bottom()) {
		WndRect screen;
		XPLMGetScreenBoundsGlobal(&screen.left(), &screen.top(),
			&screen.right(), &screen.bottom());
		if (!screen.contains(_initPos.tl) ||
			!screen.contains(_initPos.tl.shiftedBy(50, -20))) {
			// top left corner is not (sufficiently) inside screen bounds
			// -> make left/botom = 0 so that wnd will be centered
			//    while retaining width/height
			_initPos.shift(-_initPos.left(), -_initPos.bottom());
		}
	}

	// If _initPos defines left/bottom already then we don't do centered
	if (_initPos.left() > 0 || _initPos.bottom() > 0) {
		// Don't center the window as we have a proper position
		if (_mode == WND_MODE_FLOAT_CENTERED)
			_mode = WND_MODE_FLOAT;
		else if (_mode == WND_MODE_FLOAT_CNT_VR)
			_mode = WND_MODE_FLOAT_OR_VR;
	}

	// Set the positioning mode
	SetMode(_mode);
}

XPImgWindow::~XPImgWindow() {
	if (flChangeWndMode)
		XPLMDestroyFlightLoop(flChangeWndMode);
	flChangeWndMode = nullptr;
}

/// Set the window mode, move the window if needed
void XPImgWindow::SetMode(WndMode _mode) {
	// Auto-promote to VR whenever X-Plane is actively in VR so a newly opened
	// window is never scheduled for a delayed 2D reposition callback.
	if (IsVREnabled() &&
		(_mode == WND_MODE_FLOAT || _mode == WND_MODE_FLOAT_CENTERED ||
		 _mode == WND_MODE_FLOAT_OR_VR || _mode == WND_MODE_FLOAT_CNT_VR)) {
		_mode = WND_MODE_VR;
	} else if (_mode == WND_MODE_FLOAT_OR_VR) {
		_mode = WND_MODE_FLOAT;
	} else if (_mode == WND_MODE_FLOAT_CNT_VR) {
		_mode = WND_MODE_FLOAT_CENTERED;
	}

	// Floating: Save current geometry to have a chance to get back there
	if (GetMode() == WND_MODE_FLOAT && _mode != WND_MODE_FLOAT)
		rectFloat = GetCurrentWindowGeometry();

	// Do set the XP window positioning mode
	SetWindowPositioningMode(toPosMode(_mode, IsVREnabled()));

	// reset a wish to re-position
	nextWinMode = WND_MODE_NONE;

	// If we pop in, then we need to explicitely set a position for the window to appear
	if (_mode == WND_MODE_FLOAT && !rectFloat.empty()) {
		SetWindowGeometry(rectFloat.left(), rectFloat.top(),
			rectFloat.right(), rectFloat.bottom());
		rectFloat.clear();
	}
	// if we set any of the "centered" modes
	// we shall set it back to floating a few flight loops later
	else if (_mode == WND_MODE_FLOAT_CENTERED) {
		nextWinMode = WND_MODE_FLOAT;           // to floating
		rectFloat.clear();                      // but don't move the window!
		XPLMScheduleFlightLoop(flChangeWndMode, -5.0, 1);  // in 5 flight loops time
	}
}

/// Get current window mode
WndMode XPImgWindow::GetMode() const {
	if (IsInVR())
		return WND_MODE_VR;
	if (IsPoppedOut())
		return WND_MODE_POPOUT;
	return WND_MODE_FLOAT;
}

// Get current window geometry as an WndRect structure
WndRect XPImgWindow::GetCurrentWindowGeometry() const {
	WndRect r;
	ImgWindow::GetCurrentWindowGeometry(r.left(), r.top(), r.right(), r.bottom());
	return r;
}

// Loose keyboard foucs, ie. return focus to X-Plane proper, if I have it now
bool XPImgWindow::ReturnKeyboardFocus() {
	if (XPLMHasKeyboardFocus(GetWindowId())) {
		XPLMTakeKeyboardFocus(0);
		return true;
	}
	return false;
}

// flight loop callback for stuff we cannot do during drawing callback
// Outside all rendering we can change things like window mode
float XPImgWindow::cbChangeWndMode(float, float, int, void* inRefcon) {
	// refcon is pointer to ImguiWidget
	XPImgWindow& wnd = *reinterpret_cast<XPImgWindow*>(inRefcon);

	// Has user requested to close the window?
	if (wnd.nextWinMode == WND_MODE_CLOSE)
		delete& wnd;

	// Has user requested a change in window mode?
	else if (wnd.nextWinMode > WND_MODE_NONE) {
		// Never yank an active VR window back to 2D floating!
		if (wnd.IsVREnabled() && wnd.nextWinMode == WND_MODE_FLOAT) {
			wnd.nextWinMode = WND_MODE_NONE;
		} else {
			wnd.SetMode(wnd.nextWinMode);
		}
	}

	return 0.0f;
}

ImFont* XPImgWindow::fontChinese = nullptr;

bool XPImgWindowInit() {
	if (ImgWindow::sFontAtlas)
		return true;
	ImgWindow::sFontAtlas = std::make_shared<ImgFontAtlas>();

#if defined(IMGUI_VERSION_NUM) && (IMGUI_VERSION_NUM >= 19200)
	// ImGui v1.92+ rasterizes glyphs on demand, avoiding massive upfront atlas bakes
	// for Cyrillic/CJK/FontAwesome glyph catalogs.
	const ImWchar* latinRanges = nullptr;
	const ImWchar* chineseRanges = nullptr;
#else
	const ImWchar* latinRanges = ImgWindow::sFontAtlas->getAtlas()->GetGlyphRangesCyrillic();
	const ImWchar* chineseRanges = ImgWindow::sFontAtlas->getAtlas()->GetGlyphRangesChineseFull();
#endif

	ImFont* baseFont = ImgWindow::sFontAtlas->AddFontFromFileTTF(
		(GetXPlanePath() + WND_STANDARD_FONT).c_str(), WND_FONT_SIZE, nullptr, latinRanges);
	if (!baseFont) {
		logMsg(BP_FATAL_LOG "%s %s", FATAL_COULD_NOT_LOAD_FONT, WND_STANDARD_FONT);
		return false;
	}

#if defined(IMGWINDOW_ENABLE_FONTAWESOME)
	// Merge full FontAwesome 5 Solid catalog with automatic -2px optical sizing (14px -> 12px)
	if (!ImgWindow::sFontAtlas->MergeFontAwesome(baseFont)) {
		logMsg(BP_ERROR_LOG "%s", WARN_NOT_LOADED_ICON_FONT);
	}
#endif

	XPImgWindow::fontChinese = ImgWindow::sFontAtlas->AddFontFromFileTTF(
		(GetXPlanePath() + CN_WND_STANDARD_FONT).c_str(), WND_FONT_SIZE, nullptr, chineseRanges);
	if (!XPImgWindow::fontChinese) {
		logMsg(BP_FATAL_LOG "%s %s", FATAL_COULD_NOT_LOAD_FONT, CN_WND_STANDARD_FONT);
		return false;
	}

#if defined(IMGWINDOW_ENABLE_FONTAWESOME)
	// Also merge FontAwesome (-2px optical sizing) into the Chinese font face
	if (!ImgWindow::sFontAtlas->MergeFontAwesome(XPImgWindow::fontChinese)) {
		logMsg(BP_ERROR_LOG "%s", WARN_NOT_LOADED_ICON_FONT);
	}
#endif

#if defined(IMGWINDOW_ENABLE_STANDARD_FONTS)
	// Load ImgWindow's 10-face Standard Typography Pack (Roboto 400/500/700/Italic/BoldItalic
	// + RobotoMono + FontAwesome) to auto-wire ImGee font roles for ImgDocWindow & Markdown
	// while keeping DejaVuSans (Font 0) and NotoSansCJK (Font 1) for localized plugin UI.
	StandardFontPackConfig packCfg;
	packCfg.baseSizePx = WND_FONT_SIZE;
	packCfg.mergeFontAwesome = true;
	ImgWindow::sFontAtlas->LoadStandardFonts(packCfg);
#endif

	// Desktop-pace tooltip hover delay (double the 25-cycle default; high-watermark
	// auto-dismiss cascades after display and stays unchanged).
	{
		static ImGui::TimedTooltip::TooltipConfig s_tipCfg;
		s_tipCfg = ImGui::TimedTooltip::GetConfig();
		s_tipCfg.hover_delay_cycles = 50;
		ImGui::TimedTooltip::SetDefaultTooltipConfig(&s_tipCfg);
	}

	return true;
}

void XPImgWindowCleanup() {
#if defined(IMGUI_VERSION_NUM) && (IMGUI_VERSION_NUM >= 19200)
	if (ImGui::GetCurrentContext() != nullptr) {
		ImGui::GetIO().Fonts = nullptr;
	}
#endif
	ImgWindow::sFontAtlas.reset();
	XPImgWindow::fontChinese = nullptr;
	ImgWindow::Shutdown();
}
