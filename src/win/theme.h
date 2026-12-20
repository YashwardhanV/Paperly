#pragma once
// Every colour Paperly paints is defined here. Other files read a resolved Theme
// and never build colours themselves, so high contrast can replace all of them.

#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace paperly {
// 0xRRGGBB to a GDI COLORREF (0x00BBGGRR).
constexpr COLORREF hex(std::uint32_t rgb) {
    return static_cast<COLORREF>(((rgb >> 16) & 0xFFu) | (rgb & 0xFF00u) | ((rgb & 0xFFu) << 16));
}

// Design tokens from docs/UI-REBUILD.md, "Design tokens and shared pieces".
enum class Token : unsigned char {
    mica, surface, paper, rule, ink, inkSecondary, accent, onAccent, ribbon, highlight, success, danger
};
constexpr std::size_t tokenCount = 12;
const wchar_t* tokenName(Token token);

enum class Scheme : unsigned char { light, dark, contrast };
// writing.ini [Editor] chrome=classic|new. Classic keeps the Phase 8 colours exactly.
enum class ChromeStyle : unsigned char { classic, modern };
// View > Follow system, Light, Dark.
enum class ThemeChoice : unsigned char { system, light, dark };

// Motion overlay blend sources (§15). Content-independent, so they stay fixed.
constexpr COLORREF motionCue = hex(0xFFB92A);
constexpr COLORREF motionShadow = hex(0x000000);

struct Theme {
    Scheme scheme{Scheme::light};
    ChromeStyle style{ChromeStyle::classic};
    std::array<COLORREF, tokenCount> tokens{};

    // Window background behind the controls, and supporting text drawn on it.
    COLORREF chrome{}, chromeSecondary{};
    // Writing surface. inks follow Ink: automatic, blue, green, plum.
    COLORREF paper{}, rule{}, code{}, highlight{};
    std::array<COLORREF, 4> inks{};
    // High contrast draws no rules (the token has no system colour).
    bool rules{true};
    // chrome=new row and field states, mixed from the tokens. High contrast uses
    // system colours: selected is Highlight, selectedInk is HighlightText.
    COLORREF selected{}, selectedRing{}, selectedInk{}, card{}, cardRing{}, hover{}, field{}, fieldRing{};

    COLORREF operator[](Token token) const { return tokens[static_cast<std::size_t>(token)]; }
    bool dark() const { return scheme == Scheme::dark; }
    bool contrast() const { return scheme == Scheme::contrast; }

    static Theme resolve(Scheme scheme, ChromeStyle style);
};

// Fixed light and dark token values, for tests and documentation.
COLORREF tokenValue(Token token, bool dark);
// The system colour index a token takes under high contrast, or -1 when it is not drawn.
int contrastIndex(Token token);

bool highContrastActive();
bool appsUseLightTheme();
Scheme detectScheme(ThemeChoice choice);

// first moved toward second by amount, 0 to 255.
COLORREF mix(COLORREF first, COLORREF second, int amount);

// WCAG 2.x contrast ratio between two colours, 1.0 to 21.0.
double contrastRatio(COLORREF first, COLORREF second);
}
