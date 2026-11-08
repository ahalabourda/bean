#pragma once
#include <windows.h>
#include <array>
#include <string>
// Keep the visual palette in one place. Layout code should only depend on
// geometry constants, while drawing code should consume these named tokens.
// This makes a future theme/settings editor a palette change rather than a
// control-by-control rewrite.
struct ThemeColors
{
    COLORREF windowTop;
    COLORREF windowBottom;
    COLORREF panelTop;
    COLORREF panelBottom;
    COLORREF panelBorder;
    COLORREF textPrimary;
    COLORREF textMuted;
    COLORREF inputBackground;
    COLORREF youtubeInputBackground;
    COLORREF inputBorder;
    COLORREF buttonBackground;
    COLORREF buttonText;
    COLORREF tooltipBackground;
    COLORREF tooltipText;
    COLORREF listSelection;
    COLORREF listRow;
    COLORREF listRowAlternate;
    COLORREF listGrid;
    COLORREF success;
    COLORREF failure;
    COLORREF warning;
    COLORREF accent;
    COLORREF accentBright;
    COLORREF controlHoverBackground;
    COLORREF controlHoverBorder;
    COLORREF controlPressedBackground;
    COLORREF controlPressedBorder;
    COLORREF controlActiveBackground;
    COLORREF controlActiveBorder;
    COLORREF controlTabBackground;
    COLORREF controlTabBorder;
    COLORREF controlDisabledBackground;
    COLORREF controlDisabledBorder;
    COLORREF controlDisabledText;
    COLORREF dropdownHoverBackground;
    COLORREF sliderTrack;
    COLORREF sliderSelection;
    COLORREF sliderMarker;
    COLORREF sliderThumb;
    COLORREF mutedDot;
    COLORREF recordingDot;
    COLORREF listSelectionInactive;
    COLORREF scrollbarTrack;
    COLORREF scrollbarThumb;
    COLORREF scrollbarThumbHover;
};

inline constexpr ThemeColors kBeanAlphaThemeColors{
    RGB(11, 14, 23),    RGB(5, 7, 14),      RGB(31, 36, 52),    RGB(18, 21, 34),    RGB(72, 86, 122),
    RGB(228, 234, 246), RGB(165, 176, 203), RGB(17, 21, 33),    RGB(31, 39, 59),    RGB(66, 79, 113),
    RGB(48, 59, 86),    RGB(235, 241, 255), RGB(22, 27, 40),    RGB(233, 239, 251), RGB(55, 76, 124),
    RGB(12, 16, 25),    RGB(16, 21, 32),    RGB(41, 50, 71),    RGB(80, 214, 142),  RGB(241, 100, 125),
    RGB(241, 204, 96),  RGB(91, 148, 255),  RGB(190, 216, 255), RGB(58, 72, 104),   RGB(104, 129, 183),
    RGB(73, 103, 166),  RGB(118, 148, 212), RGB(59, 77, 119),   RGB(190, 216, 255), RGB(32, 38, 56),
    RGB(76, 94, 136),   RGB(32, 38, 55),    RGB(56, 67, 95),    RGB(127, 139, 167), RGB(55, 76, 124),
    RGB(13, 18, 29),    RGB(73, 103, 166),  RGB(189, 214, 255), RGB(233, 239, 251), RGB(138, 151, 183),
    RGB(255, 112, 130), RGB(34, 42, 61),    RGB(12, 16, 25),    RGB(72, 86, 122),   RGB(104, 129, 183),
};

// UI-thread-owned active palette. It starts with Bean Alpha and is replaced
// when the user selects another preset in Customize.
inline ThemeColors kThemeColors = kBeanAlphaThemeColors;

constexpr COLORREF MixThemeColors(COLORREF first, COLORREF second, int secondWeightPercent)
{
    const int weight = secondWeightPercent < 0 ? 0 : (secondWeightPercent > 100 ? 100 : secondWeightPercent);
    const int firstWeight = 100 - weight;
    const auto mixChannel = [firstWeight, weight](int firstChannel, int secondChannel) {
        return (firstChannel * firstWeight + secondChannel * weight + 50) / 100;
    };
    return RGB(mixChannel(GetRValue(first), GetRValue(second)), mixChannel(GetGValue(first), GetGValue(second)),
               mixChannel(GetBValue(first), GetBValue(second)));
}

inline ThemeColors MakeThemePalette(COLORREF windowTop, COLORREF windowBottom, COLORREF panelTop, COLORREF panelBottom,
                                    COLORREF panelBorder, COLORREF textPrimary, COLORREF textMuted,
                                    COLORREF inputBackground, COLORREF buttonBackground, COLORREF accent,
                                    COLORREF accentBright, COLORREF success, COLORREF failure, COLORREF warning)
{
    const COLORREF youtubeInputBackground = MixThemeColors(inputBackground, panelTop, 35);
    const COLORREF inputBorder = MixThemeColors(panelBorder, textMuted, 35);
    const COLORREF tooltipBackground = MixThemeColors(windowTop, windowBottom, 60);
    const COLORREF listSelection = MixThemeColors(accent, panelBottom, 55);
    const COLORREF listRow = MixThemeColors(inputBackground, panelBottom, 25);
    const COLORREF listRowAlternate = MixThemeColors(panelBottom, inputBackground, 45);
    const COLORREF listGrid = MixThemeColors(panelBorder, panelBottom, 50);
    const COLORREF controlHoverBackground = MixThemeColors(buttonBackground, accent, 35);
    const COLORREF controlHoverBorder = MixThemeColors(accentBright, panelBorder, 35);
    const COLORREF controlPressedBackground = MixThemeColors(buttonBackground, accent, 60);
    const COLORREF controlPressedBorder = accent;
    const COLORREF controlActiveBackground = MixThemeColors(accent, panelBottom, 35);
    const COLORREF controlActiveBorder = accentBright;
    const COLORREF controlTabBackground = MixThemeColors(buttonBackground, windowTop, 30);
    const COLORREF controlTabBorder = MixThemeColors(panelBorder, windowTop, 40);
    const COLORREF controlDisabledBackground = MixThemeColors(panelBottom, windowTop, 35);
    const COLORREF controlDisabledBorder = MixThemeColors(panelBorder, windowTop, 45);
    const COLORREF controlDisabledText = MixThemeColors(textMuted, windowTop, 35);
    const COLORREF dropdownHoverBackground = listSelection;
    const COLORREF sliderTrack = panelBorder;
    const COLORREF sliderSelection = accent;
    const COLORREF sliderMarker = accentBright;
    const COLORREF sliderThumb = textPrimary;
    const COLORREF mutedDot = controlTabBorder;
    const COLORREF recordingDot = failure;
    const COLORREF listSelectionInactive = MixThemeColors(listSelection, panelBottom, 45);
    const COLORREF scrollbarTrack = MixThemeColors(panelBottom, windowTop, 35);
    const COLORREF scrollbarThumb = MixThemeColors(panelBorder, textMuted, 25);
    const COLORREF scrollbarThumbHover = MixThemeColors(accent, panelBorder, 45);
    return {windowTop,
            windowBottom,
            panelTop,
            panelBottom,
            panelBorder,
            textPrimary,
            textMuted,
            inputBackground,
            youtubeInputBackground,
            inputBorder,
            buttonBackground,
            textPrimary,
            tooltipBackground,
            textPrimary,
            listSelection,
            listRow,
            listRowAlternate,
            listGrid,
            success,
            failure,
            warning,
            accent,
            accentBright,
            controlHoverBackground,
            controlHoverBorder,
            controlPressedBackground,
            controlPressedBorder,
            controlActiveBackground,
            controlActiveBorder,
            controlTabBackground,
            controlTabBorder,
            controlDisabledBackground,
            controlDisabledBorder,
            controlDisabledText,
            dropdownHoverBackground,
            sliderTrack,
            sliderSelection,
            sliderMarker,
            sliderThumb,
            mutedDot,
            recordingDot,
            listSelectionInactive,
            scrollbarTrack,
            scrollbarThumb,
            scrollbarThumbHover};
}

struct ThemeDefinition
{
    const char *id;
    const wchar_t *displayName;
    ThemeColors colors;
};

inline const std::array<ThemeDefinition, 10> kThemeDefinitions{
    {{"bean_alpha", L"Bean Alpha", kBeanAlphaThemeColors},
     {"midnight_roast", L"Midnight Roast",
      MakeThemePalette(RGB(10, 12, 20), RGB(4, 5, 10), RGB(34, 31, 46), RGB(19, 17, 29), RGB(91, 72, 113),
                       RGB(244, 237, 255), RGB(186, 171, 204), RGB(22, 19, 34), RGB(53, 43, 67), RGB(177, 112, 255),
                       RGB(218, 177, 255), RGB(100, 224, 158), RGB(255, 108, 146), RGB(255, 207, 103))},
     {"mocha", L"Mocha",
      MakeThemePalette(RGB(29, 18, 15), RGB(14, 8, 7), RGB(65, 42, 32), RGB(36, 22, 18), RGB(126, 83, 61),
                       RGB(255, 242, 225), RGB(207, 168, 137), RGB(35, 21, 17), RGB(82, 48, 36), RGB(222, 139, 83),
                       RGB(255, 190, 120), RGB(111, 214, 135), RGB(239, 108, 100), RGB(255, 211, 111))},
     {"matcha", L"Matcha",
      MakeThemePalette(RGB(13, 23, 18), RGB(6, 12, 9), RGB(31, 53, 42), RGB(16, 31, 24), RGB(70, 112, 88),
                       RGB(232, 248, 235), RGB(162, 197, 173), RGB(15, 29, 22), RGB(37, 67, 48), RGB(102, 194, 126),
                       RGB(170, 235, 157), RGB(102, 221, 145), RGB(246, 111, 118), RGB(244, 211, 101))},
     {"ocean", L"Ocean",
      MakeThemePalette(RGB(8, 20, 31), RGB(3, 9, 16), RGB(24, 53, 70), RGB(12, 28, 40), RGB(54, 115, 143),
                       RGB(226, 246, 255), RGB(154, 194, 213), RGB(10, 27, 39), RGB(25, 65, 88), RGB(64, 173, 225),
                       RGB(139, 221, 255), RGB(85, 218, 173), RGB(245, 108, 127), RGB(245, 204, 92))},
     {"berry", L"Berry",
      MakeThemePalette(RGB(27, 10, 23), RGB(13, 4, 12), RGB(61, 25, 52), RGB(33, 12, 29), RGB(125, 57, 105),
                       RGB(255, 234, 249), RGB(211, 159, 194), RGB(32, 12, 28), RGB(79, 31, 67), RGB(226, 91, 167),
                       RGB(255, 157, 211), RGB(103, 220, 155), RGB(255, 101, 137), RGB(255, 211, 104))},
     {"sunset", L"Sunset",
      MakeThemePalette(RGB(31, 15, 12), RGB(15, 6, 7), RGB(72, 35, 30), RGB(39, 17, 19), RGB(137, 69, 58),
                       RGB(255, 238, 224), RGB(211, 164, 146), RGB(39, 17, 18), RGB(92, 41, 34), RGB(239, 126, 78),
                       RGB(255, 181, 107), RGB(101, 219, 157), RGB(255, 103, 115), RGB(255, 213, 104))},
     {"lavender", L"Lavender",
      MakeThemePalette(RGB(18, 15, 32), RGB(8, 6, 18), RGB(45, 37, 68), RGB(24, 18, 42), RGB(95, 80, 142),
                       RGB(241, 238, 255), RGB(181, 171, 211), RGB(24, 19, 43), RGB(59, 47, 91), RGB(145, 121, 235),
                       RGB(198, 177, 255), RGB(104, 224, 169), RGB(248, 105, 135), RGB(246, 210, 102))},
     {"ember", L"Ember",
      MakeThemePalette(RGB(25, 17, 10), RGB(12, 7, 4), RGB(58, 39, 24), RGB(31, 19, 10), RGB(125, 82, 43),
                       RGB(255, 244, 222), RGB(210, 178, 128), RGB(31, 19, 10), RGB(79, 47, 23), RGB(232, 143, 53),
                       RGB(255, 195, 102), RGB(105, 222, 145), RGB(248, 102, 100), RGB(255, 216, 100))},
     {"high_contrast", L"High Contrast",
      MakeThemePalette(RGB(0, 0, 0), RGB(0, 0, 0), RGB(20, 20, 20), RGB(5, 5, 5), RGB(130, 130, 130),
                       RGB(255, 255, 255), RGB(220, 220, 220), RGB(15, 15, 15), RGB(42, 42, 42), RGB(0, 170, 255),
                       RGB(100, 220, 255), RGB(0, 255, 120), RGB(255, 70, 90), RGB(255, 220, 0))}}};

inline const ThemeDefinition *FindThemeDefinition(const std::string &id)
{
    for (const auto &theme : kThemeDefinitions)
    {
        if (id == theme.id)
        {
            return &theme;
        }
    }
    return &kThemeDefinitions.front();
}

inline size_t ThemeIndexForId(const std::string &id)
{
    for (size_t index = 0; index < kThemeDefinitions.size(); ++index)
    {
        if (id == kThemeDefinitions[index].id)
        {
            return index;
        }
    }
    return 0;
}

// Compatibility aliases keep existing drawing code readable while ensuring
// the actual values above remain centralized.
inline COLORREF &kColorWindowTop = kThemeColors.windowTop;
inline COLORREF &kColorWindowBottom = kThemeColors.windowBottom;
inline COLORREF &kColorPanelTop = kThemeColors.panelTop;
inline COLORREF &kColorPanelBottom = kThemeColors.panelBottom;
inline COLORREF &kColorPanelBorder = kThemeColors.panelBorder;
inline COLORREF &kColorTextPrimary = kThemeColors.textPrimary;
inline COLORREF &kColorTextMuted = kThemeColors.textMuted;
inline COLORREF &kColorInputBg = kThemeColors.inputBackground;
inline COLORREF &kColorYouTubeInputBg = kThemeColors.youtubeInputBackground;
inline COLORREF &kColorInputBorder = kThemeColors.inputBorder;
inline COLORREF &kColorButtonBg = kThemeColors.buttonBackground;
inline COLORREF &kColorButtonText = kThemeColors.buttonText;
inline COLORREF &kColorTooltipBg = kThemeColors.tooltipBackground;
inline COLORREF &kColorTooltipText = kThemeColors.tooltipText;
inline COLORREF &kColorListSelection = kThemeColors.listSelection;
inline COLORREF &kColorListRow = kThemeColors.listRow;
inline COLORREF &kColorListRowAlt = kThemeColors.listRowAlternate;
inline COLORREF &kColorListGrid = kThemeColors.listGrid;
inline COLORREF &kColorSuccess = kThemeColors.success;
inline COLORREF &kColorFailure = kThemeColors.failure;
inline COLORREF &kColorWarning = kThemeColors.warning;
inline constexpr int kMinClientWidth = 930;
inline constexpr int kMinClientHeight = 560;
inline constexpr int kSpecIconSizePx = 16;
inline constexpr int kSpecIconCanvasSizePx = 18;
inline constexpr int kSpecIconVerticalOffsetPx = 1;

struct VisualTheme
{
    HFONT uiFont = nullptr;
    HFONT mutedHintFont = nullptr;
    HFONT mutedItalicHintFont = nullptr;
    HFONT statusIndicatorFont = nullptr;
    HFONT recordingsFont = nullptr;
    HFONT scissorsFont = nullptr;
    HFONT headingFont = nullptr;
    HBRUSH inputBrush = nullptr;
    HBRUSH youtubeInputBrush = nullptr;
    HBRUSH buttonBrush = nullptr;
    HBRUSH panelSolidBrush = nullptr;
    HBRUSH panelBorderBrush = nullptr;
    HBRUSH tooltipBrush = nullptr;
    // Cached for owner-draw hot paths (status glyphs, list grids, dots).
    HPEN successPen = nullptr;
    HPEN failurePen = nullptr;
    HPEN listGridPen = nullptr;
    HPEN mutedDotPen = nullptr;
    HPEN recordingDotPen = nullptr;
    HBRUSH successBrush = nullptr;
    HBRUSH failureBrush = nullptr;
    HBRUSH mutedDotBrush = nullptr;
    HBRUSH recordingDotBrush = nullptr;
};

extern VisualTheme gTheme;
void EnsureThemeResources();
void RebuildThemeColorResources();
void DestroyThemeResources();

bool EnsureUiDrawingGdiplus();

void FillStyledButtonParentBackground(HDC hdc, HWND button, const RECT &buttonRc, HWND mainWindow);
