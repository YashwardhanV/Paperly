// U0: every renderer draws the shared shapes, 1,000 frames leave GDI and USER
// object counts flat, a failed frame falls back to GDI, and every icon is valid.
#include "canvas.h"

#include <cstdio>
#include <set>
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

constexpr SIZE frame{360, 124};
constexpr COLORREF background = RGB(236, 234, 226), fill = RGB(43, 84, 196), ink = RGB(34, 36, 31);

struct Target {
    HDC dc{CreateCompatibleDC(nullptr)};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    Target() {
        const auto screen = GetDC(nullptr);
        bitmap = CreateCompatibleBitmap(screen, frame.cx, frame.cy);
        ReleaseDC(nullptr, screen);
        previous = SelectObject(dc, bitmap);
    }
    ~Target() {
        SelectObject(dc, previous);
        DeleteObject(bitmap);
        DeleteDC(dc);
    }
    COLORREF at(int x, int y) const { return GetPixel(dc, x, y); }
    bool inked(RECT area) const {
        for (int y = area.top; y < area.bottom; ++y)
            for (int x = area.left; x < area.right; ++x)
                if (at(x, y) != background) return true;
        return false;
    }
};

void draw(Canvas& c, HFONT font) {
    c.fillRound({8, 8, 232, 42}, 8.f, fill);
    c.strokeRound({240, 8, 352, 42}, 6.f, ink, 1.f);
    c.text(L"Search notes and commands", {244, 8, 348, 42}, font, ink, DT_SINGLELINE | DT_VCENTER);
    c.focusRing({8, 8, 232, 42}, 8.f, ink, 96);
    int x = 8;
    for (std::size_t i = 0; i < 12; ++i, x += 24) c.icon(static_cast<Icon>(i), x, 56, 20, ink);
    c.icon(Icon::settings, 8, 88, 16, ink);
}

DWORD objects(DWORD kind) { return GetGuiResources(GetCurrentProcess(), kind); }

void checkRenderer(Renderer renderer, HFONT font) {
    const auto name = narrow(rendererName(renderer));
    preferRenderer(renderer);
    Target target;
    Canvas canvas;
    require(canvas.begin(frame, background), name + " begins");
    draw(canvas, font);
    require(canvas.end(target.dc), name + " ends");
    const bool remote = GetSystemMetrics(SM_REMOTESESSION) != 0;
    const bool expected = canvas.renderer() == renderer || (remote && canvas.renderer() == Renderer::gdi);
    require(expected, name + " is the renderer used, got " + narrow(rendererName(canvas.renderer())));
    require(target.at(120, 25) == fill, name + " fills a rounded rect");
    require(target.at(0, 0) == background, name + " clears to the background");
    require(target.inked({8, 56, 28, 76}), name + " draws an icon");
    require(target.inked({248, 12, 348, 38}), name + " draws text");
    require(target.inked({240, 8, 352, 10}), name + " strokes a rounded rect");
    require(canvas.bufferBytes() == static_cast<std::size_t>(frame.cx) * frame.cy * 4, name + " buffer size");

    // Warm up, then 1,000 frames must not leak a single GDI or USER object.
    for (int i = 0; i < 20; ++i) {
        canvas.begin(frame, background);
        draw(canvas, font);
        canvas.end(target.dc);
    }
    const auto gdi = objects(GR_GDIOBJECTS), user = objects(GR_USEROBJECTS);
    LARGE_INTEGER frequency{}, start{}, stop{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&start);
    bool all = true;
    for (int i = 0; i < 1000; ++i) {
        all = canvas.begin(frame, background) && all;
        draw(canvas, font);
        all = canvas.end(target.dc) && all;
    }
    QueryPerformanceCounter(&stop);
    require(all, name + " draws 1,000 frames");
    require(objects(GR_GDIOBJECTS) == gdi, name + " GDI objects flat: " + std::to_string(gdi) + " -> " +
                                               std::to_string(objects(GR_GDIOBJECTS)));
    require(objects(GR_USEROBJECTS) == user, name + " USER objects flat");
    std::printf("%-12s 1,000 frames, %.3f ms a frame, GDI objects %lu, USER objects %lu\n", name.c_str(),
                (stop.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart / 1000, gdi, user);
    canvas.release();
    require(canvas.bufferBytes() == 0, name + " releases its buffer");
}

void checkFallback(HFONT font) {
    preferRenderer(Renderer::gdiplus);
    require(activeRenderer() != Renderer::gdi || GetSystemMetrics(SM_REMOTESESSION), "GDI+ active");
    simulateRenderFailure();
    Target target;
    Canvas canvas;
    const auto control = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, frame.cx, frame.cy, nullptr, nullptr,
                                         GetModuleHandleW(nullptr), nullptr);
    require(control != nullptr, "probe window");
    int draws{};
    const bool painted = canvas.paint(control, target.dc, background, [&](Canvas& c) {
        ++draws;
        draw(c, font);
    });
    require(painted, "a failed frame is painted again");
    require(draws == 2, "the failed frame is drawn twice, got " + std::to_string(draws));
    require(canvas.renderer() == Renderer::gdi && activeRenderer() == Renderer::gdi, "falls back to GDI");
    require(target.at(120, 25) == fill, "the GDI fallback frame is on screen");
    preferRenderer(Renderer::gdiplus);
    require(activeRenderer() == Renderer::gdiplus || GetSystemMetrics(SM_REMOTESESSION), "choosing again clears the failure");

    // attach() frees the buffer when the control goes away.
    canvas.attach(control);
    canvas.paint(control, target.dc, background, [&](Canvas& c) { draw(c, font); });
    require(canvas.bufferBytes() != 0, "attached canvas holds a buffer");
    DestroyWindow(control);
    require(canvas.bufferBytes() == 0, "destroying the control frees the buffer");
    std::printf("Fallback: a failed GDI+ frame was redrawn with GDI\n");
}

void checkShutdown(HFONT font) {
    Target target;
    Canvas canvas;
    for (const auto renderer : {Renderer::gdiplus, Renderer::direct2d}) {
        preferRenderer(renderer);
        canvas.begin(frame, background);
        draw(canvas, font);
        require(canvas.end(target.dc), "draws before shutdown");
        shutdownRenderers();
        preferRenderer(renderer);
        require(canvas.begin(frame, background), "begins after shutdown");
        draw(canvas, font);
        require(canvas.end(target.dc) && target.at(120, 25) == fill,
                narrow(rendererName(renderer)) + " draws again after shutdown");
    }
    canvas.release();
    shutdownRenderers();
}

void checkIcons() {
    std::set<std::string> names;
    for (std::size_t i = 0; i < iconCount; ++i) {
        const auto icon = static_cast<Icon>(i);
        require(validIcon(icon), std::string("icon ") + iconData(icon).name + " parses inside the 24-unit grid");
        require(names.insert(iconData(icon).name).second, std::string("icon name ") + iconData(icon).name + " unique");
    }
    std::printf("Icons: %zu valid, unique names\n", iconCount);
}

void checkNames() {
    for (const auto r : {Renderer::gdi, Renderer::gdiplus, Renderer::direct2d, Renderer::direct2dSoftware}) {
        Renderer parsed{};
        require(parseRenderer(rendererName(r), parsed) && parsed == r, "renderer name round trip");
    }
    Renderer parsed{};
    require(!parseRenderer(L"opengl", parsed) && !parseRenderer(L"", parsed), "unknown renderer names");
}
}

int main() {
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    const auto font = CreateFontIndirectW(&metrics.lfMessageFont);
    checkNames();
    checkIcons();
    for (const auto r : {Renderer::gdi, Renderer::gdiplus, Renderer::direct2d, Renderer::direct2dSoftware})
        checkRenderer(r, font);
    checkFallback(font);
    checkShutdown(font);
    DeleteObject(font);
    std::printf(failures ? "%d canvas checks failed\n" : "Canvas checks passed\n", failures);
    return failures ? 1 : 0;
}
