#pragma once

#include <windows.h>

namespace copyp::theme {

// 6-digit hex 0xRRGGBB → COLORREF (which is 0x00BBGGRR).
constexpr COLORREF Hex(uint32_t rgb) {
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

// Palette tuned to match the screenshots' pale-blue accent on white.
constexpr COLORREF kBg            = Hex(0xF4F6FA);     // overall window bg
constexpr COLORREF kPanel         = Hex(0xFFFFFF);     // search/footer panel
constexpr COLORREF kBgAlt         = Hex(0xEDF1F7);
constexpr COLORREF kBorder        = Hex(0xE3E7EE);
constexpr COLORREF kBorderSoft    = Hex(0xEAEEF4);
constexpr COLORREF kText          = Hex(0x1F2937);
constexpr COLORREF kTextDim       = Hex(0x6B7280);
constexpr COLORREF kTextMuted     = Hex(0x9AA3B2);
constexpr COLORREF kAccent        = Hex(0x5B6FA5);     // selected pill bg
constexpr COLORREF kAccentSoft    = Hex(0xE2E8F4);     // unselected pill bg
constexpr COLORREF kAccentText    = Hex(0xFFFFFF);
constexpr COLORREF kHover         = Hex(0xE6ECF5);
constexpr COLORREF kSelection     = Hex(0xD9E1F0);
constexpr COLORREF kStar          = Hex(0xC79A2B);
constexpr COLORREF kDanger        = Hex(0xE05656);

constexpr int kRowHeight       = 72;
constexpr int kHeaderHeight    = 36;
constexpr int kSearchHeight    = 52;
constexpr int kTabsHeight      = 50;
constexpr int kFooterHeight    = 40;
constexpr int kPaddingX        = 16;
constexpr int kIconSize        = 16;
constexpr int kPillRadius      = 18;

}  // namespace copyp::theme
