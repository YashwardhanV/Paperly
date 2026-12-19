#pragma once
// Anti-aliased chrome drawing on one cached back buffer per control.
// U0 measures the renderers against the §06 memory gate; the decision record is
// docs/adr/0001-chrome-renderer.md. Plain GDI stays as the fallback for remote
// sessions and render failures (§03). Renderers start lazily on the first frame,
// after the editor already accepts input.

#include "icons.h"

#include <windows.h>

#include <cstddef>
#include <memory>
#include <string_view>

namespace paperly {
enum class Renderer : unsigned char { gdi, gdiplus, direct2d, direct2dSoftware };
const wchar_t* rendererName(Renderer renderer);
// Accepts gdi, gdiplus, d2d and d2d-software.
bool parseRenderer(std::wstring_view name, Renderer& renderer);

// Process-wide renderer choice, UI thread only.
Renderer preferredRenderer();
void preferRenderer(Renderer renderer);
// The renderer new frames use after remote-session and failure fallbacks.
Renderer activeRenderer();
// Test hook: behave as if the preferred renderer failed to draw.
void simulateRenderFailure();
// Releases renderer devices and unloads their modules. A canvas used later
// drops its stale device objects and starts again.
void shutdownRenderers();
// True when the icon's path parses and stays inside the 24-unit grid.
bool validIcon(Icon icon);

class Canvas {
public:
    Canvas();
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    // Starts a frame of the given pixel size, cleared to background. Returns false
    // when there is nothing to draw or no memory for the buffer.
    bool begin(SIZE size, COLORREF background);
    // Geometry is in pixels; callers scale DIP by the window DPI.
    void fillRound(const RECT& area, float radius, COLORREF color);
    void strokeRound(const RECT& area, float radius, COLORREF color, float width);
    // format takes DrawText flags. Single-line text ends with an ellipsis when it does not fit.
    void text(std::wstring_view value, const RECT& area, HFONT font, COLORREF color, UINT format);
    void icon(Icon icon, int x, int y, int size, COLORREF color);
    // A 2 DIP ring drawn inside area.
    void focusRing(const RECT& area, float radius, COLORREF color, UINT dpi);
    // Copies the frame to target at origin and ends it. Returns false if the
    // renderer failed; the next frame then uses GDI.
    bool end(HDC target, POINT origin = {0, 0});

    // Frees the back buffer and device resources, for a hidden control.
    void release();
    Renderer renderer() const { return used_; }
    std::size_t bufferBytes() const;
    // Paints control's client area through draw(canvas), reusing this canvas's buffer.
    template<class Draw>
    bool paint(HWND control, HDC target, COLORREF background, Draw&& draw) {
        RECT client{};
        GetClientRect(control, &client);
        // A failed renderer frame is drawn again at once with the GDI fallback.
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!begin({client.right, client.bottom}, background)) return false;
            draw(*this);
            if (end(target)) return true;
        }
        return false;
    }
    // Subclasses control so the buffer is released on hide and destroy.
    void attach(HWND control);

    struct Backend;
private:
    static LRESULT CALLBACK watch(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data);
    bool buffer(SIZE size);
    HDC dc_{};
    HBITMAP bitmap_{}, previous_{};
    SIZE size_{};
    bool drawing_{};
    Renderer used_{Renderer::gdi};
    std::unique_ptr<Backend> backend_;
    HWND attached_{};
};
}
