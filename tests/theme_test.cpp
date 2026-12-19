// U0 exit gate: every text and background pair in the token table meets WCAG
// contrast (4.5:1 for text, 3:1 for focus rings and marks) in light and dark;
// high contrast takes system colours; chrome=classic keeps the Phase 8 colours.
#include "theme.h"

#include <cstdio>
#include <stdexcept>
#include <string>

using namespace paperly;

namespace {
int failures{};

void require(bool value, const std::string& message) {
    if (!value) {
        std::printf("FAIL %s\n", message.c_str());
        ++failures;
    }
}

std::string narrow(const wchar_t* text) {
    std::string out;
    for (; *text; ++text) out += static_cast<char>(*text);
    return out;
}

struct Pair {
    Token text, background;
    double minimum;
    const char* use;
};

// Where each colour is drawn. success and ribbon text appear only on surface
// and paper (footer, study panel, note list); on mica they are marks (3:1).
constexpr Pair pairs[] = {
    {Token::ink, Token::mica, 4.5, "title bar and sidebar text"},
    {Token::ink, Token::surface, 4.5, "note list and sheet text"},
    {Token::ink, Token::paper, 4.5, "editor text"},
    {Token::inkSecondary, Token::mica, 4.5, "sidebar counts and hints"},
    {Token::inkSecondary, Token::surface, 4.5, "note list meta"},
    {Token::inkSecondary, Token::paper, 4.5, "editor footer"},
    {Token::onAccent, Token::accent, 4.5, "primary button label"},
    {Token::accent, Token::mica, 4.5, "accent text on chrome"},
    {Token::accent, Token::surface, 4.5, "accent text in lists"},
    {Token::accent, Token::paper, 4.5, "link text in the editor"},
    {Token::ink, Token::highlight, 4.5, "authored highlight"},
    {Token::success, Token::surface, 4.5, "saved tick label in lists"},
    {Token::success, Token::paper, 4.5, "saved label in the footer"},
    {Token::danger, Token::mica, 4.5, "delete in menus"},
    {Token::danger, Token::surface, 4.5, "save error in lists"},
    {Token::danger, Token::paper, 4.5, "save error banner"},
    {Token::ribbon, Token::surface, 4.5, "ribbon labels in the study panel"},
    {Token::ribbon, Token::paper, 4.5, "ribbon labels in the margin"},
    {Token::accent, Token::mica, 3.0, "focus ring on chrome"},
    {Token::accent, Token::surface, 3.0, "focus ring on lists and sheets"},
    {Token::accent, Token::paper, 3.0, "focus ring on the editor"},
    {Token::ribbon, Token::mica, 3.0, "ribbon mark on chrome"},
    {Token::success, Token::mica, 3.0, "saved tick on chrome"},
};

void checkTokens() {
    for (const bool dark : {false, true}) {
        const auto theme = Theme::resolve(dark ? Scheme::dark : Scheme::light, ChromeStyle::modern);
        std::printf("%s tokens\n", dark ? "Dark" : "Light");
        for (const auto& pair : pairs) {
            const auto ratio = contrastRatio(theme[pair.text], theme[pair.background]);
            std::printf("  %-13s on %-8s %5.2f:1 (needs %.1f) %s\n", narrow(tokenName(pair.text)).c_str(),
                        narrow(tokenName(pair.background)).c_str(), ratio, pair.minimum, pair.use);
            require(ratio >= pair.minimum, std::string(dark ? "dark " : "light ") + narrow(tokenName(pair.text)) +
                                               " on " + narrow(tokenName(pair.background)));
        }
        // Not text: kept for the record. Light success and ribbon on mica sit at 4.2:1.
        for (const auto text : {Token::success, Token::ribbon}) {
            std::printf("  note: %s on mica %.2f:1, used as a mark only\n", narrow(tokenName(text)).c_str(),
                        contrastRatio(theme[text], theme[Token::mica]));
        }
    }
}

void checkTable() {
    // docs/UI-REBUILD.md, "Design tokens and shared pieces".
    constexpr std::uint32_t light[]{0xECEAE2, 0xF7F5EE, 0xFFFDF7, 0xE8E3D5, 0x22241F, 0x5A5E55,
                                    0x2B54C4, 0xFFFFFF, 0x9A6216, 0xFCE7A1, 0x3E7A4F, 0xB3261E};
    constexpr std::uint32_t dark[]{0x1B1C1A, 0x20211F, 0x232422, 0x33362F, 0xEDEAE0, 0xB4B5AC,
                                   0x8FB0FF, 0x10142A, 0xE9BC70, 0x6B5318, 0x7CC48F, 0xFFB4AB};
    constexpr int system[]{COLOR_WINDOW, COLOR_WINDOW, COLOR_WINDOW, -1, COLOR_WINDOWTEXT, COLOR_WINDOWTEXT,
                           COLOR_HIGHLIGHT, COLOR_HIGHLIGHTTEXT, COLOR_HOTLIGHT, COLOR_HIGHLIGHT,
                           COLOR_WINDOWTEXT, COLOR_WINDOWTEXT};
    for (std::size_t i = 0; i < tokenCount; ++i) {
        const auto token = static_cast<Token>(i);
        require(tokenValue(token, false) == hex(light[i]), "light value of " + narrow(tokenName(token)));
        require(tokenValue(token, true) == hex(dark[i]), "dark value of " + narrow(tokenName(token)));
        require(contrastIndex(token) == system[i], "high contrast colour of " + narrow(tokenName(token)));
    }
    require(hex(0x123456) == RGB(0x12, 0x34, 0x56), "hex() channel order");
    require(contrastRatio(hex(0x000000), hex(0xFFFFFF)) > 20.99, "black on white is 21:1");
    require(contrastRatio(hex(0x777777), hex(0x777777)) == 1.0, "a colour on itself is 1:1");
}

void checkContrast() {
    for (const auto style : {ChromeStyle::classic, ChromeStyle::modern}) {
        const auto theme = Theme::resolve(Scheme::contrast, style);
        require(theme.contrast() && !theme.dark() && !theme.rules, "high contrast scheme flags");
        for (std::size_t i = 0; i < tokenCount; ++i) {
            const auto token = static_cast<Token>(i);
            const int index = contrastIndex(token);
            require(theme[token] == GetSysColor(index < 0 ? COLOR_WINDOW : index),
                    "high contrast token " + narrow(tokenName(token)));
        }
        require(theme.paper == GetSysColor(COLOR_WINDOW), "high contrast paper");
        require(theme.code == theme.paper, "high contrast code background");
        for (const auto ink : theme.inks) require(ink == GetSysColor(COLOR_WINDOWTEXT), "high contrast ink");
    }
    const auto classic = Theme::resolve(Scheme::contrast, ChromeStyle::classic);
    require(classic.chrome == GetSysColor(COLOR_BTNFACE) && classic.chromeSecondary == GetSysColor(COLOR_BTNTEXT),
            "classic high contrast chrome");
}

void checkClassic() {
    // The Phase 8 literals from main.cpp palette() and Surface::resolve(), unchanged.
    const auto light = Theme::resolve(Scheme::light, ChromeStyle::classic);
    require(light.chrome == RGB(240, 238, 231) && light.chromeSecondary == RGB(80, 84, 75), "classic light chrome");
    require(light.paper == RGB(250, 248, 241) && light.rule == RGB(216, 216, 204), "classic light paper");
    require(light.code == RGB(230, 232, 233) && light.highlight == RGB(255, 225, 124), "classic light code and highlight");
    require(light.inks[0] == RGB(34, 36, 31) && light.inks[1] == RGB(22, 73, 133) && light.inks[2] == RGB(25, 88, 60) &&
            light.inks[3] == RGB(110, 47, 95), "classic light inks");
    const auto dark = Theme::resolve(Scheme::dark, ChromeStyle::classic);
    require(dark.chrome == RGB(25, 26, 24) && dark.chromeSecondary == RGB(192, 193, 184), "classic dark chrome");
    require(dark.paper == RGB(32, 33, 31) && dark.rule == RGB(61, 65, 59), "classic dark paper");
    require(dark.code == RGB(48, 50, 51) && dark.highlight == RGB(95, 73, 14), "classic dark code and highlight");
    require(dark.inks[0] == RGB(242, 239, 230) && dark.inks[1] == RGB(166, 212, 255) &&
            dark.inks[2] == RGB(158, 224, 184) && dark.inks[3] == RGB(247, 186, 227), "classic dark inks");
    require(motionCue == RGB(255, 185, 42) && motionShadow == RGB(0, 0, 0), "motion blend colours");
    for (const auto& theme : {light, dark}) {
        std::printf("Classic %s: secondary on chrome %.2f:1, automatic ink on paper %.2f:1\n",
                    theme.dark() ? "dark" : "light", contrastRatio(theme.chromeSecondary, theme.chrome),
                    contrastRatio(theme.inks[0], theme.paper));
        require(contrastRatio(theme.chromeSecondary, theme.chrome) >= 4.5, "classic secondary text");
        for (const auto ink : theme.inks) require(contrastRatio(ink, theme.paper) >= 4.5, "classic ink on paper");
        require(contrastRatio(theme.inks[0], theme.highlight) >= 4.5, "classic ink on highlight");
    }
}

void checkModern() {
    for (const bool dark : {false, true}) {
        const auto theme = Theme::resolve(dark ? Scheme::dark : Scheme::light, ChromeStyle::modern);
        const auto classic = Theme::resolve(dark ? Scheme::dark : Scheme::light, ChromeStyle::classic);
        require(theme.chrome == theme[Token::mica] && theme.chromeSecondary == theme[Token::inkSecondary] &&
                theme.paper == theme[Token::paper] && theme.rule == theme[Token::rule] &&
                theme.highlight == theme[Token::highlight] && theme.inks[0] == theme[Token::ink],
                "chrome=new reads the tokens");
        // Note inks and code stay content colours, shared with classic.
        require(theme.inks[1] == classic.inks[1] && theme.code == classic.code, "content colours shared");
        for (const auto ink : theme.inks) require(contrastRatio(ink, theme.paper) >= 4.5, "chrome=new ink on paper");
        require(contrastRatio(theme.inks[0], theme.code) >= 4.5, "chrome=new ink on code");
    }
}
}

int main() {
    try {
        checkTable();
        checkTokens();
        checkContrast();
        checkClassic();
        checkModern();
    } catch (const std::exception& error) {
        std::printf("FAIL %s\n", error.what());
        return 1;
    }
    std::printf(failures ? "%d theme checks failed\n" : "Theme checks passed\n", failures);
    return failures ? 1 : 0;
}
