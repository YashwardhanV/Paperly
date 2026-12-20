#include "theme.h"

#include <algorithm>
#include <cmath>

namespace paperly {
namespace {
constexpr std::size_t index(Token token) { return static_cast<std::size_t>(token); }

// docs/UI-REBUILD.md token table, in Token order.
constexpr std::array<COLORREF, tokenCount> lightTokens{
    hex(0xECEAE2), hex(0xF7F5EE), hex(0xFFFDF7), hex(0xE8E3D5), hex(0x22241F), hex(0x5A5E55),
    hex(0x2B54C4), hex(0xFFFFFF), hex(0x9A6216), hex(0xFCE7A1), hex(0x3E7A4F), hex(0xB3261E)};
constexpr std::array<COLORREF, tokenCount> darkTokens{
    hex(0x1B1C1A), hex(0x20211F), hex(0x232422), hex(0x33362F), hex(0xEDEAE0), hex(0xB4B5AC),
    hex(0x8FB0FF), hex(0x10142A), hex(0xE9BC70), hex(0x6B5318), hex(0x7CC48F), hex(0xFFB4AB)};
// -1: not drawn in high contrast.
constexpr std::array<int, tokenCount> contrastTokens{
    COLOR_WINDOW, COLOR_WINDOW, COLOR_WINDOW, -1, COLOR_WINDOWTEXT, COLOR_WINDOWTEXT,
    COLOR_HIGHLIGHT, COLOR_HIGHLIGHTTEXT, COLOR_HOTLIGHT, COLOR_HIGHLIGHT, COLOR_WINDOWTEXT, COLOR_WINDOWTEXT};
constexpr std::array<const wchar_t*, tokenCount> names{
    L"mica", L"surface", L"paper", L"rule", L"ink", L"inkSecondary",
    L"accent", L"onAccent", L"ribbon", L"highlight", L"success", L"danger"};

// Phase 8 colours (§13), kept byte for byte for chrome=classic.
struct Classic {
    COLORREF chrome, secondary, paper, rule, code, highlight;
    std::array<COLORREF, 4> inks;
};
constexpr Classic classicLight{hex(0xF0EEE7), hex(0x50544B), hex(0xFAF8F1), hex(0xD8D8CC), hex(0xE6E8E9), hex(0xFFE17C),
                               {hex(0x22241F), hex(0x164985), hex(0x19583C), hex(0x6E2F5F)}};
constexpr Classic classicDark{hex(0x191A18), hex(0xC0C1B8), hex(0x20211F), hex(0x3D413B), hex(0x303233), hex(0x5F490E),
                              {hex(0xF2EFE6), hex(0xA6D4FF), hex(0x9EE0B8), hex(0xF7BAE3)}};

double channel(unsigned value) {
    const double c = value / 255.0;
    return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double luminance(COLORREF color) {
    return 0.2126 * channel(GetRValue(color)) + 0.7152 * channel(GetGValue(color)) + 0.0722 * channel(GetBValue(color));
}
}

const wchar_t* tokenName(Token token) { return names[index(token)]; }

COLORREF tokenValue(Token token, bool dark) { return (dark ? darkTokens : lightTokens)[index(token)]; }

int contrastIndex(Token token) { return contrastTokens[index(token)]; }

Theme Theme::resolve(Scheme scheme, ChromeStyle style) {
    Theme theme;
    theme.scheme = scheme;
    theme.style = style;
    const bool dark = scheme == Scheme::dark;
    if (scheme == Scheme::contrast) {
        for (std::size_t i = 0; i < tokenCount; ++i)
            theme.tokens[i] = GetSysColor(contrastTokens[i] < 0 ? COLOR_WINDOW : contrastTokens[i]);
        const auto text = GetSysColor(COLOR_WINDOWTEXT);
        theme.rules = false;
        theme.paper = GetSysColor(COLOR_WINDOW);
        theme.code = theme.paper;
        theme.highlight = GetSysColor(COLOR_HIGHLIGHT);
        theme.inks = {text, text, text, text};
        theme.selected = theme.selectedRing = GetSysColor(COLOR_HIGHLIGHT);
        theme.selectedInk = GetSysColor(COLOR_HIGHLIGHTTEXT);
        theme.card = theme.hover = theme.field = GetSysColor(COLOR_WINDOW);
        theme.cardRing = theme.fieldRing = text;
        if (style == ChromeStyle::classic) {
            theme.chrome = GetSysColor(COLOR_BTNFACE);
            theme.chromeSecondary = GetSysColor(COLOR_BTNTEXT);
            theme.rule = classicLight.rule;  // Never drawn in high contrast.
        } else {
            theme.chrome = theme[Token::mica];
            theme.chromeSecondary = theme[Token::inkSecondary];
            theme.rule = theme.paper;
        }
        return theme;
    }
    theme.tokens = dark ? darkTokens : lightTokens;
    const auto& classic = dark ? classicDark : classicLight;
    theme.inks = classic.inks;
    theme.code = classic.code;
    if (style == ChromeStyle::classic) {
        theme.chrome = classic.chrome;
        theme.chromeSecondary = classic.secondary;
        theme.paper = classic.paper;
        theme.rule = classic.rule;
        theme.highlight = classic.highlight;
    } else {
        theme.chrome = theme[Token::mica];
        theme.chromeSecondary = theme[Token::inkSecondary];
        theme.paper = theme[Token::paper];
        theme.rule = theme[Token::rule];
        theme.highlight = theme[Token::highlight];
        theme.inks[0] = theme[Token::ink];
    }
    const auto paper = theme[Token::paper], ink = theme[Token::ink], accent = theme[Token::accent];
    theme.selected = mix(paper, accent, dark ? 40 : 24);
    theme.selectedRing = mix(paper, accent, dark ? 110 : 80);
    theme.selectedInk = ink;
    theme.card = dark ? mix(theme[Token::surface], ink, 14) : paper;
    theme.cardRing = mix(theme[Token::rule], ink, dark ? 40 : 30);
    theme.hover = mix(theme[Token::surface], ink, dark ? 18 : 12);
    theme.field = mix(theme[Token::mica], paper, 170);
    theme.fieldRing = mix(theme[Token::rule], ink, dark ? 30 : 22);
    return theme;
}

COLORREF mix(COLORREF first, COLORREF second, int amount) {
    amount = std::clamp(amount, 0, 255);
    const auto blend = [amount](unsigned a, unsigned b) {
        return static_cast<BYTE>((a * (255 - amount) + b * amount + 127) / 255);
    };
    return RGB(blend(GetRValue(first), GetRValue(second)), blend(GetGValue(first), GetGValue(second)),
               blend(GetBValue(first), GetBValue(second)));
}

bool highContrastActive() {
    HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

bool appsUseLightTheme() {
    DWORD light = 1;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light != 0;
}

Scheme detectScheme(ThemeChoice choice) {
    if (highContrastActive()) return Scheme::contrast;
    if (choice == ThemeChoice::dark || (choice == ThemeChoice::system && !appsUseLightTheme())) return Scheme::dark;
    return Scheme::light;
}

double contrastRatio(COLORREF first, COLORREF second) {
    const auto a = luminance(first);
    const auto b = luminance(second);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}
}
