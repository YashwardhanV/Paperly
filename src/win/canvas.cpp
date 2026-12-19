#include "canvas.h"

#include <commctrl.h>
#include <d2d1.h>
#include <dwrite.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace paperly {
namespace {
// Chosen in docs/adr/0001-chrome-renderer.md.
constexpr Renderer defaultRenderer = Renderer::gdiplus;
constexpr float iconStroke = 1.75f;  // In 24-unit icon space.

template<class T>
T procedure(HMODULE module, const char* name) {
    return reinterpret_cast<T>(reinterpret_cast<void (*)()>(GetProcAddress(module, name)));
}

template<class T>
void drop(T*& object) {
    if (object) object->Release();
    object = nullptr;
}

// ---- Icon paths -------------------------------------------------------------

struct PathOp {
    char kind;
    float v[6];
};

bool number(const char*& p, float& value) {
    while (*p == ' ' || *p == ',') ++p;
    const char* start = p;
    bool negative{};
    if (*p == '-') { negative = true; ++p; }
    float whole{}, scale{1};
    bool digits{}, fraction{};
    for (; (*p >= '0' && *p <= '9') || *p == '.'; ++p) {
        if (*p == '.') {
            if (fraction) return false;
            fraction = true;
            continue;
        }
        digits = true;
        if (fraction) scale /= 10;
        whole = fraction ? whole + (*p - '0') * scale : whole * 10 + (*p - '0');
    }
    if (!digits) { p = start; return false; }
    value = negative ? -whole : whole;
    return true;
}

std::vector<PathOp> parseIcon(const char* path) {
    std::vector<PathOp> ops;
    for (const char* p = path; *p;) {
        if (*p == ' ') { ++p; continue; }
        PathOp op{*p++, {}};
        int count{};
        switch (op.kind) {
        case 'M': case 'L': count = 2; break;
        case 'C': count = 6; break;
        case 'O': case 'D': count = 3; break;
        case 'Z': count = 0; break;
        default: return {};
        }
        for (int i = 0; i < count; ++i) if (!number(p, op.v[i])) return {};
        ops.push_back(op);
    }
    return ops;
}

// ---- GDI+ flat API, loaded on first use ---------------------------------------

using GpStatus = int;
struct GpStartupInput {
    UINT32 version;
    void* debug;
    BOOL suppressThread;
    BOOL suppressCodecs;
};
struct GpStartupOutput {
    GpStatus(WINAPI* hook)(ULONG_PTR*);
    void(WINAPI* unhook)(ULONG_PTR);
};
constexpr int smoothingAntiAlias = 4, pixelOffsetHalf = 4, unitPixel = 2, capRound = 2, joinRound = 2, fillWinding = 1;

struct GdiPlus {
    HMODULE module{};
    ULONG_PTR token{}, hookToken{};
    GpStartupOutput output{};
    GpStatus(WINAPI* startup)(ULONG_PTR*, const GpStartupInput*, GpStartupOutput*){};
    void(WINAPI* shutdown)(ULONG_PTR){};
    GpStatus(WINAPI* createFromHdc)(HDC, void**){};
    GpStatus(WINAPI* deleteGraphics)(void*){};
    GpStatus(WINAPI* smoothing)(void*, int){};
    GpStatus(WINAPI* pixelOffset)(void*, int){};
    GpStatus(WINAPI* getDc)(void*, HDC*){};
    GpStatus(WINAPI* releaseDc)(void*, HDC){};
    GpStatus(WINAPI* createFill)(DWORD, void**){};
    GpStatus(WINAPI* fillColor)(void*, DWORD){};
    GpStatus(WINAPI* deleteBrush)(void*){};
    GpStatus(WINAPI* createPen)(DWORD, float, int, void**){};
    GpStatus(WINAPI* penColor)(void*, DWORD){};
    GpStatus(WINAPI* penWidth)(void*, float){};
    GpStatus(WINAPI* penCap)(void*, int, int, int){};
    GpStatus(WINAPI* penJoin)(void*, int){};
    GpStatus(WINAPI* deletePen)(void*){};
    GpStatus(WINAPI* createPath)(int, void**){};
    GpStatus(WINAPI* resetPath)(void*){};
    GpStatus(WINAPI* deletePath)(void*){};
    GpStatus(WINAPI* startFigure)(void*){};
    GpStatus(WINAPI* closeFigure)(void*){};
    GpStatus(WINAPI* addLine)(void*, float, float, float, float){};
    GpStatus(WINAPI* addBezier)(void*, float, float, float, float, float, float, float, float){};
    GpStatus(WINAPI* addArc)(void*, float, float, float, float, float, float){};
    GpStatus(WINAPI* addEllipse)(void*, float, float, float, float){};
    GpStatus(WINAPI* fillPath)(void*, void*, void*){};
    GpStatus(WINAPI* drawPath)(void*, void*, void*){};

    bool load() {
        module = LoadLibraryExW(L"gdiplus.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) return false;
        bool complete = true;
        const auto bind = [&](auto& target, const char* name) {
            target = procedure<std::remove_reference_t<decltype(target)>>(module, name);
            complete = complete && target;
        };
        bind(startup, "GdiplusStartup");
        bind(shutdown, "GdiplusShutdown");
        bind(createFromHdc, "GdipCreateFromHDC");
        bind(deleteGraphics, "GdipDeleteGraphics");
        bind(smoothing, "GdipSetSmoothingMode");
        bind(pixelOffset, "GdipSetPixelOffsetMode");
        bind(getDc, "GdipGetDC");
        bind(releaseDc, "GdipReleaseDC");
        bind(createFill, "GdipCreateSolidFill");
        bind(fillColor, "GdipSetSolidFillColor");
        bind(deleteBrush, "GdipDeleteBrush");
        bind(createPen, "GdipCreatePen1");
        bind(penColor, "GdipSetPenColor");
        bind(penWidth, "GdipSetPenWidth");
        bind(penCap, "GdipSetPenLineCap197819");
        bind(penJoin, "GdipSetPenLineJoin");
        bind(deletePen, "GdipDeletePen");
        bind(createPath, "GdipCreatePath");
        bind(resetPath, "GdipResetPath");
        bind(deletePath, "GdipDeletePath");
        bind(startFigure, "GdipStartPathFigure");
        bind(closeFigure, "GdipClosePathFigure");
        bind(addLine, "GdipAddPathLine");
        bind(addBezier, "GdipAddPathBezier");
        bind(addArc, "GdipAddPathArc");
        bind(addEllipse, "GdipAddPathEllipse");
        bind(fillPath, "GdipFillPath");
        bind(drawPath, "GdipDrawPath");
        // No background thread: the UI thread drives the notification hook.
        const GpStartupInput input{1, nullptr, TRUE, TRUE};
        if (complete && startup(&token, &input, &output) == 0) {
            if (!output.hook || output.hook(&hookToken) == 0) return true;
            shutdown(token);
        }
        FreeLibrary(module);
        *this = {};
        return false;
    }

    void unload() {
        if (!module) return;
        if (output.unhook) output.unhook(hookToken);
        shutdown(token);
        FreeLibrary(module);
        *this = {};
    }
};

DWORD argb(COLORREF color) {
    return 0xFF000000u | (static_cast<DWORD>(GetRValue(color)) << 16) | (static_cast<DWORD>(GetGValue(color)) << 8) |
           GetBValue(color);
}

// ---- Direct2D and DirectWrite, loaded on first use --------------------------------

struct Direct2D {
    HMODULE d2d{}, dwrite{};
    ID2D1Factory* factory{};
    IDWriteFactory* write{};
    IDWriteGdiInterop* interop{};
    ID2D1StrokeStyle* round{};
    struct Format {
        LOGFONTW font;
        IDWriteTextFormat* format;
        IDWriteInlineObject* ellipsis;
    };
    std::vector<Format> formats;

    bool load() {
        d2d = LoadLibraryExW(L"d2d1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        dwrite = LoadLibraryExW(L"dwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (d2d && dwrite) {
            using CreateFactory = HRESULT(WINAPI*)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS*, void**);
            using CreateWrite = HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
            const auto create = procedure<CreateFactory>(d2d, "D2D1CreateFactory");
            const auto createWrite = procedure<CreateWrite>(dwrite, "DWriteCreateFactory");
            D2D1_STROKE_STYLE_PROPERTIES stroke{D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                D2D1_LINE_JOIN_ROUND, 10.f, D2D1_DASH_STYLE_SOLID, 0.f};
            if (create && createWrite &&
                SUCCEEDED(create(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                                 reinterpret_cast<void**>(&factory))) &&
                SUCCEEDED(createWrite(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                      reinterpret_cast<IUnknown**>(&write))) &&
                SUCCEEDED(write->GetGdiInterop(&interop)) &&
                SUCCEEDED(factory->CreateStrokeStyle(&stroke, nullptr, 0, &round))) return true;
        }
        unload();
        return false;
    }

    void unload() {
        for (auto& f : formats) {
            drop(f.ellipsis);
            drop(f.format);
        }
        formats.clear();
        drop(round);
        drop(interop);
        drop(write);
        drop(factory);
        if (dwrite) FreeLibrary(dwrite);
        if (d2d) FreeLibrary(d2d);
        d2d = dwrite = nullptr;
    }

    const Format* format(HFONT font) {
        LOGFONTW logical{};
        if (!GetObjectW(font ? font : GetStockObject(DEFAULT_GUI_FONT), sizeof(logical), &logical)) return nullptr;
        for (const auto& f : formats)
            if (!std::memcmp(&f.font, &logical, sizeof(logical))) return &f;
        IDWriteFont* face{};
        IDWriteFontFamily* family{};
        IDWriteLocalizedStrings* names{};
        Format made{logical, nullptr, nullptr};
        if (SUCCEEDED(interop->CreateFontFromLOGFONT(&logical, &face)) && SUCCEEDED(face->GetFontFamily(&family)) &&
            SUCCEEDED(family->GetFamilyNames(&names))) {
            UINT32 index{}, length{};
            BOOL exists{};
            if (FAILED(names->FindLocaleName(L"en-us", &index, &exists)) || !exists) index = 0;
            if (SUCCEEDED(names->GetStringLength(index, &length))) {
                std::wstring name(length + 1, L'\0');
                if (SUCCEEDED(names->GetString(index, name.data(), length + 1))) {
                    name.resize(length);
                    const float size = logical.lfHeight < 0 ? static_cast<float>(-logical.lfHeight)
                                       : logical.lfHeight ? logical.lfHeight * 0.8f : 12.f;
                    if (SUCCEEDED(write->CreateTextFormat(name.c_str(), nullptr, face->GetWeight(), face->GetStyle(),
                                                          face->GetStretch(), size, L"", &made.format)))
                        write->CreateEllipsisTrimmingSign(made.format, &made.ellipsis);
                }
            }
        }
        drop(names);
        drop(family);
        drop(face);
        if (!made.format) return nullptr;
        if (formats.size() >= 8) {
            drop(formats.front().ellipsis);
            drop(formats.front().format);
            formats.erase(formats.begin());
        }
        formats.push_back(made);
        return &formats.back();
    }
};

D2D1_COLOR_F color(COLORREF value) {
    return {GetRValue(value) / 255.f, GetGValue(value) / 255.f, GetBValue(value) / 255.f, 1.f};
}

// ---- Process-wide renderer state ---------------------------------------------------

struct Devices {
    Renderer preferred{defaultRenderer};
    bool failed{}, simulate{};
    unsigned epoch{1};
    GdiPlus gdiplus;
    Direct2D direct2d;
    bool gdiplusTried{}, direct2dTried{};

    bool ready(Renderer renderer) {
        switch (renderer) {
        case Renderer::gdi: return true;
        case Renderer::gdiplus:
            if (!gdiplusTried) {
                gdiplusTried = true;
                gdiplus.load();
            }
            return gdiplus.module != nullptr;
        case Renderer::direct2d:
        case Renderer::direct2dSoftware:
            if (!direct2dTried) {
                direct2dTried = true;
                direct2d.load();
            }
            return direct2d.factory != nullptr;
        }
        return false;
    }
};

// Never destroyed: unloading system modules during static destruction is unsafe.
Devices& devices() {
    static auto* state = new Devices;
    return *state;
}
}

// ---- Per-canvas device objects ------------------------------------------------------

struct Canvas::Backend {
    unsigned epoch{};
    // GDI+
    void* graphics{};
    void* fill{};
    void* pen{};
    void* path{};
    // Direct2D
    ID2D1DCRenderTarget* target{};
    Renderer targetKind{};
    ID2D1SolidColorBrush* brush{};

    bool current() const { return epoch == devices().epoch; }

    void release() {
        if (!current()) {
            // The devices were shut down; their objects went with them.
            *this = {};
            epoch = devices().epoch;
            return;
        }
        auto& g = devices().gdiplus;
        if (g.module) {
            if (graphics) g.deleteGraphics(graphics);
            if (path) g.deletePath(path);
            if (pen) g.deletePen(pen);
            if (fill) g.deleteBrush(fill);
        }
        graphics = path = pen = fill = nullptr;
        drop(brush);
        drop(target);
    }
};

const wchar_t* rendererName(Renderer renderer) {
    switch (renderer) {
    case Renderer::gdi: return L"gdi";
    case Renderer::gdiplus: return L"gdiplus";
    case Renderer::direct2d: return L"d2d";
    case Renderer::direct2dSoftware: return L"d2d-software";
    }
    return L"";
}

bool parseRenderer(std::wstring_view name, Renderer& renderer) {
    for (const auto r : {Renderer::gdi, Renderer::gdiplus, Renderer::direct2d, Renderer::direct2dSoftware}) {
        if (name == rendererName(r)) {
            renderer = r;
            return true;
        }
    }
    return false;
}

Renderer preferredRenderer() { return devices().preferred; }

void preferRenderer(Renderer renderer) {
    auto& d = devices();
    d.preferred = renderer;
    d.failed = false;
}

Renderer activeRenderer() {
    auto& d = devices();
    if (d.failed || GetSystemMetrics(SM_REMOTESESSION)) return Renderer::gdi;
    if (!d.ready(d.preferred)) {
        d.failed = true;
        return Renderer::gdi;
    }
    return d.preferred;
}

void simulateRenderFailure() { devices().simulate = true; }

void shutdownRenderers() {
    auto& d = devices();
    d.gdiplus.unload();
    d.direct2d.unload();
    d.gdiplusTried = d.direct2dTried = false;
    d.failed = d.simulate = false;
    ++d.epoch;
}

bool validIcon(Icon icon) {
    const auto ops = parseIcon(iconData(icon).path);
    if (ops.empty()) return false;
    const auto inside = [](float v) { return v >= 0.f && v <= 24.f; };
    for (const auto& op : ops) {
        switch (op.kind) {
        case 'M': case 'L':
            if (!inside(op.v[0]) || !inside(op.v[1])) return false;
            break;
        case 'C':
            for (float v : op.v) if (!inside(v)) return false;
            break;
        case 'O': case 'D':
            if (op.v[2] <= 0 || !inside(op.v[0] - op.v[2]) || !inside(op.v[0] + op.v[2]) ||
                !inside(op.v[1] - op.v[2]) || !inside(op.v[1] + op.v[2])) return false;
            break;
        }
    }
    return ops.front().kind == 'M' || ops.front().kind == 'O' || ops.front().kind == 'D';
}

Canvas::Canvas() : backend_(std::make_unique<Backend>()) { backend_->epoch = devices().epoch; }

Canvas::~Canvas() {
    if (attached_) RemoveWindowSubclass(attached_, watch, reinterpret_cast<UINT_PTR>(this));
    release();
    if (dc_) DeleteDC(dc_);
}

std::size_t Canvas::bufferBytes() const {
    return bitmap_ ? static_cast<std::size_t>(size_.cx) * static_cast<std::size_t>(size_.cy) * 4 : 0;
}

bool Canvas::buffer(SIZE size) {
    if (bitmap_ && size_.cx == size.cx && size_.cy == size.cy) return true;
    if (!dc_ && !(dc_ = CreateCompatibleDC(nullptr))) return false;
    if (bitmap_) {
        SelectObject(dc_, previous_);
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = size.cx;
    info.bmiHeader.biHeight = -size.cy;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits{};
    bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap_) return false;
    previous_ = static_cast<HBITMAP>(SelectObject(dc_, bitmap_));
    size_ = size;
    return true;
}

void Canvas::release() {
    if (drawing_) return;
    backend_->release();
    if (bitmap_) {
        SelectObject(dc_, previous_);
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }
    size_ = {};
}

bool Canvas::begin(SIZE size, COLORREF background) {
    if (drawing_ || size.cx <= 0 || size.cy <= 0) return false;
    if (!backend_->current()) backend_->release();
    if (!buffer(size)) return false;
    RECT all{0, 0, size.cx, size.cy};
    SetDCBrushColor(dc_, background);
    FillRect(dc_, &all, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    used_ = activeRenderer();
    auto& b = *backend_;
    auto& d = devices();
    if (used_ == Renderer::gdiplus) {
        auto& g = d.gdiplus;
        if (g.createFromHdc(dc_, &b.graphics) == 0) {
            g.smoothing(b.graphics, smoothingAntiAlias);
            g.pixelOffset(b.graphics, pixelOffsetHalf);
            if ((b.fill || g.createFill(0xFF000000u, &b.fill) == 0) &&
                (b.pen || (g.createPen(0xFF000000u, 1.f, unitPixel, &b.pen) == 0 &&
                           g.penCap(b.pen, capRound, capRound, capRound) == 0 && g.penJoin(b.pen, joinRound) == 0)) &&
                (b.path || g.createPath(fillWinding, &b.path) == 0)) {
                drawing_ = true;
                return true;
            }
        }
        d.failed = true;
        backend_->release();
        used_ = Renderer::gdi;
    } else if (used_ == Renderer::direct2d || used_ == Renderer::direct2dSoftware) {
        if (b.target && b.targetKind != used_) {
            drop(b.brush);
            drop(b.target);
        }
        if (!b.target) {
            D2D1_RENDER_TARGET_PROPERTIES properties{};
            properties.type = used_ == Renderer::direct2dSoftware ? D2D1_RENDER_TARGET_TYPE_SOFTWARE
                                                                  : D2D1_RENDER_TARGET_TYPE_DEFAULT;
            properties.pixelFormat = {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE};
            properties.dpiX = properties.dpiY = 96.f;
            const auto black = color(0);
            if (SUCCEEDED(d.direct2d.factory->CreateDCRenderTarget(&properties, &b.target)) &&
                SUCCEEDED(b.target->CreateSolidColorBrush(&black, nullptr, &b.brush))) {
                b.targetKind = used_;
                b.target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
            } else {
                drop(b.brush);
                drop(b.target);
            }
        }
        if (b.target && SUCCEEDED(b.target->BindDC(dc_, &all))) {
            b.target->BeginDraw();
            const auto clear = color(background);
            b.target->Clear(&clear);
            drawing_ = true;
            return true;
        }
        d.failed = true;
        used_ = Renderer::gdi;
    }
    drawing_ = true;
    return true;
}

bool Canvas::end(HDC target, POINT origin) {
    if (!drawing_) return false;
    drawing_ = false;
    auto& b = *backend_;
    auto& d = devices();
    bool drawn = true;
    if (used_ == Renderer::gdiplus) {
        d.gdiplus.deleteGraphics(b.graphics);
        b.graphics = nullptr;
    } else if ((used_ == Renderer::direct2d || used_ == Renderer::direct2dSoftware) && b.target) {
        const auto result = b.target->EndDraw();
        if (result == static_cast<HRESULT>(D2DERR_RECREATE_TARGET)) {
            drop(b.brush);
            drop(b.target);
            drawn = false;
        } else if (FAILED(result)) {
            d.failed = true;
            drawn = false;
        }
    }
    if (used_ != Renderer::gdi && std::exchange(d.simulate, false)) {
        d.failed = true;
        drawn = false;
    }
    if (drawn) BitBlt(target, origin.x, origin.y, size_.cx, size_.cy, dc_, 0, 0, SRCCOPY);
    return drawn;
}

void Canvas::fillRound(const RECT& area, float radius, COLORREF value) {
    if (!drawing_ || area.right <= area.left || area.bottom <= area.top) return;
    auto& b = *backend_;
    if (used_ == Renderer::gdiplus) {
        auto& g = devices().gdiplus;
        const float x = static_cast<float>(area.left), y = static_cast<float>(area.top);
        const float w = static_cast<float>(area.right - area.left), h = static_cast<float>(area.bottom - area.top);
        const float r = std::min({radius * 2, w, h});
        g.resetPath(b.path);
        if (r <= 0) {
            g.addLine(b.path, x, y, x + w, y);
            g.addLine(b.path, x + w, y, x + w, y + h);
            g.addLine(b.path, x + w, y + h, x, y + h);
        } else {
            g.addArc(b.path, x, y, r, r, 180, 90);
            g.addArc(b.path, x + w - r, y, r, r, 270, 90);
            g.addArc(b.path, x + w - r, y + h - r, r, r, 0, 90);
            g.addArc(b.path, x, y + h - r, r, r, 90, 90);
        }
        g.closeFigure(b.path);
        g.fillColor(b.fill, argb(value));
        g.fillPath(b.graphics, b.fill, b.path);
    } else if (used_ != Renderer::gdi && b.target) {
        const D2D1_ROUNDED_RECT shape{{static_cast<float>(area.left), static_cast<float>(area.top),
                                       static_cast<float>(area.right), static_cast<float>(area.bottom)}, radius, radius};
        const auto c = color(value);
        b.brush->SetColor(&c);
        b.target->FillRoundedRectangle(&shape, b.brush);
    } else {
        const auto pen = SelectObject(dc_, GetStockObject(NULL_PEN));
        const auto brush = SelectObject(dc_, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc_, value);
        const int d = static_cast<int>(std::lround(radius * 2));
        RoundRect(dc_, area.left, area.top, area.right + 1, area.bottom + 1, d, d);
        SelectObject(dc_, brush);
        SelectObject(dc_, pen);
    }
}

void Canvas::strokeRound(const RECT& area, float radius, COLORREF value, float width) {
    if (!drawing_ || area.right <= area.left || area.bottom <= area.top || width <= 0) return;
    auto& b = *backend_;
    const float inset = width / 2;
    if (used_ == Renderer::gdiplus) {
        auto& g = devices().gdiplus;
        const float x = area.left + inset, y = area.top + inset;
        const float w = area.right - area.left - width, h = area.bottom - area.top - width;
        if (w <= 0 || h <= 0) return;
        const float r = std::min({std::max(0.f, radius - inset) * 2, w, h});
        g.resetPath(b.path);
        if (r <= 0) {
            g.addLine(b.path, x, y, x + w, y);
            g.addLine(b.path, x + w, y, x + w, y + h);
            g.addLine(b.path, x + w, y + h, x, y + h);
        } else {
            g.addArc(b.path, x, y, r, r, 180, 90);
            g.addArc(b.path, x + w - r, y, r, r, 270, 90);
            g.addArc(b.path, x + w - r, y + h - r, r, r, 0, 90);
            g.addArc(b.path, x, y + h - r, r, r, 90, 90);
        }
        g.closeFigure(b.path);
        g.penColor(b.pen, argb(value));
        g.penWidth(b.pen, width);
        g.drawPath(b.graphics, b.pen, b.path);
    } else if (used_ != Renderer::gdi && b.target) {
        const float r = std::max(0.f, radius - inset);
        const D2D1_ROUNDED_RECT shape{{area.left + inset, area.top + inset, area.right - inset, area.bottom - inset}, r, r};
        const auto c = color(value);
        b.brush->SetColor(&c);
        b.target->DrawRoundedRectangle(&shape, b.brush, width, nullptr);
    } else {
        const auto pen = CreatePen(PS_INSIDEFRAME, std::max(1, static_cast<int>(std::lround(width))), value);
        const auto old = SelectObject(dc_, pen);
        const auto brush = SelectObject(dc_, GetStockObject(NULL_BRUSH));
        const int d = static_cast<int>(std::lround(radius * 2));
        RoundRect(dc_, area.left, area.top, area.right, area.bottom, d, d);
        SelectObject(dc_, brush);
        SelectObject(dc_, old);
        DeleteObject(pen);
    }
}

void Canvas::text(std::wstring_view value, const RECT& area, HFONT font, COLORREF ink, UINT format) {
    if (!drawing_ || value.empty() || area.right <= area.left || area.bottom <= area.top) return;
    auto& b = *backend_;
    const bool single = (format & DT_SINGLELINE) != 0;
    if ((used_ == Renderer::direct2d || used_ == Renderer::direct2dSoftware) && b.target) {
        if (const auto* f = devices().direct2d.format(font)) {
            auto* layout = f->format;
            layout->SetTextAlignment(format & DT_CENTER ? DWRITE_TEXT_ALIGNMENT_CENTER :
                                     format & DT_RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
            layout->SetParagraphAlignment(!single ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR :
                                          format & DT_VCENTER ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER :
                                          format & DT_BOTTOM ? DWRITE_PARAGRAPH_ALIGNMENT_FAR : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            layout->SetWordWrapping(single ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);
            const DWRITE_TRIMMING trimming{single ? DWRITE_TRIMMING_GRANULARITY_CHARACTER : DWRITE_TRIMMING_GRANULARITY_NONE, 0, 0};
            layout->SetTrimming(&trimming, single ? f->ellipsis : nullptr);
            const D2D1_RECT_F box{static_cast<float>(area.left), static_cast<float>(area.top),
                                  static_cast<float>(area.right), static_cast<float>(area.bottom)};
            const auto c = color(ink);
            b.brush->SetColor(&c);
            b.target->DrawText(value.data(), static_cast<UINT>(value.size()), layout, &box, b.brush,
                               D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
            return;
        }
    }
    HDC dc = dc_;
    auto& g = devices().gdiplus;
    const bool borrowed = used_ == Renderer::gdiplus && g.getDc(b.graphics, &dc) == 0;
    if (used_ == Renderer::gdiplus && !borrowed) return;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ink);
    const auto old = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    RECT box = area;
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &box,
              format | DT_NOPREFIX | (single ? DT_END_ELLIPSIS : 0u));
    SelectObject(dc, old);
    if (borrowed) g.releaseDc(b.graphics, dc);
}

void Canvas::icon(Icon which, int x, int y, int size, COLORREF ink) {
    if (!drawing_ || size <= 0) return;
    const auto ops = parseIcon(iconData(which).path);
    const float scale = size / 24.f;
    const float width = std::max(1.f, iconStroke * scale);
    const auto px = [&](float v) { return x + v * scale; };
    const auto py = [&](float v) { return y + v * scale; };
    auto& b = *backend_;
    if (used_ == Renderer::gdiplus) {
        auto& g = devices().gdiplus;
        g.resetPath(b.path);
        float cx{}, cy{};
        for (const auto& op : ops) {
            switch (op.kind) {
            case 'M': g.startFigure(b.path); cx = px(op.v[0]); cy = py(op.v[1]); break;
            case 'L': g.addLine(b.path, cx, cy, px(op.v[0]), py(op.v[1])); cx = px(op.v[0]); cy = py(op.v[1]); break;
            case 'C':
                g.addBezier(b.path, cx, cy, px(op.v[0]), py(op.v[1]), px(op.v[2]), py(op.v[3]), px(op.v[4]), py(op.v[5]));
                cx = px(op.v[4]);
                cy = py(op.v[5]);
                break;
            case 'Z': g.closeFigure(b.path); break;
            case 'O':
                g.startFigure(b.path);
                g.addEllipse(b.path, px(op.v[0] - op.v[2]), py(op.v[1] - op.v[2]), 2 * op.v[2] * scale, 2 * op.v[2] * scale);
                break;
            }
        }
        g.penColor(b.pen, argb(ink));
        g.penWidth(b.pen, width);
        g.drawPath(b.graphics, b.pen, b.path);
        g.resetPath(b.path);
        bool dots{};
        for (const auto& op : ops) {
            if (op.kind != 'D') continue;
            g.addEllipse(b.path, px(op.v[0] - op.v[2]), py(op.v[1] - op.v[2]), 2 * op.v[2] * scale, 2 * op.v[2] * scale);
            dots = true;
        }
        if (dots) {
            g.fillColor(b.fill, argb(ink));
            g.fillPath(b.graphics, b.fill, b.path);
        }
    } else if (used_ != Renderer::gdi && b.target) {
        auto& d2d = devices().direct2d;
        const auto c = color(ink);
        b.brush->SetColor(&c);
        ID2D1PathGeometry* geometry{};
        ID2D1GeometrySink* sink{};
        if (SUCCEEDED(d2d.factory->CreatePathGeometry(&geometry)) && SUCCEEDED(geometry->Open(&sink))) {
            bool open{};
            for (const auto& op : ops) {
                switch (op.kind) {
                case 'M':
                    if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->BeginFigure({px(op.v[0]), py(op.v[1])}, D2D1_FIGURE_BEGIN_HOLLOW);
                    open = true;
                    break;
                case 'L': sink->AddLine({px(op.v[0]), py(op.v[1])}); break;
                case 'C': {
                    const D2D1_BEZIER_SEGMENT curve{{px(op.v[0]), py(op.v[1])}, {px(op.v[2]), py(op.v[3])},
                                                    {px(op.v[4]), py(op.v[5])}};
                    sink->AddBezier(&curve);
                    break;
                }
                case 'Z':
                    if (open) sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    open = false;
                    break;
                }
            }
            if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
            if (SUCCEEDED(sink->Close())) b.target->DrawGeometry(geometry, b.brush, width, d2d.round);
        }
        drop(sink);
        drop(geometry);
        for (const auto& op : ops) {
            if (op.kind != 'O' && op.kind != 'D') continue;
            const D2D1_ELLIPSE shape{{px(op.v[0]), py(op.v[1])}, op.v[2] * scale, op.v[2] * scale};
            if (op.kind == 'O') b.target->DrawEllipse(&shape, b.brush, width, d2d.round);
            else b.target->FillEllipse(&shape, b.brush);
        }
    } else {
        LOGBRUSH stroke{BS_SOLID, ink, 0};
        const auto pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND,
                                      std::max(1, static_cast<int>(std::lround(width))), &stroke, 0, nullptr);
        const auto oldPen = SelectObject(dc_, pen);
        const auto oldBrush = SelectObject(dc_, GetStockObject(NULL_BRUSH));
        const auto at = [&](float vx, float vy) { return POINT{std::lround(px(vx)), std::lround(py(vy))}; };
        BeginPath(dc_);
        for (const auto& op : ops) {
            switch (op.kind) {
            case 'M': { const auto p = at(op.v[0], op.v[1]); MoveToEx(dc_, p.x, p.y, nullptr); break; }
            case 'L': { const auto p = at(op.v[0], op.v[1]); LineTo(dc_, p.x, p.y); break; }
            case 'C': {
                const POINT curve[]{at(op.v[0], op.v[1]), at(op.v[2], op.v[3]), at(op.v[4], op.v[5])};
                PolyBezierTo(dc_, curve, 3);
                break;
            }
            case 'Z': CloseFigure(dc_); break;
            case 'O': {
                const auto a = at(op.v[0] - op.v[2], op.v[1] - op.v[2]);
                const auto z = at(op.v[0] + op.v[2], op.v[1] + op.v[2]);
                Ellipse(dc_, a.x, a.y, z.x, z.y);
                break;
            }
            }
        }
        EndPath(dc_);
        StrokePath(dc_);
        SelectObject(dc_, GetStockObject(NULL_PEN));
        SelectObject(dc_, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc_, ink);
        for (const auto& op : ops) {
            if (op.kind != 'D') continue;
            const auto a = at(op.v[0] - op.v[2], op.v[1] - op.v[2]);
            const auto z = at(op.v[0] + op.v[2], op.v[1] + op.v[2]);
            Ellipse(dc_, a.x, a.y, z.x + 1, z.y + 1);
        }
        SelectObject(dc_, oldBrush);
        SelectObject(dc_, oldPen);
        DeleteObject(pen);
    }
}

void Canvas::focusRing(const RECT& area, float radius, COLORREF ink, UINT dpi) {
    strokeRound(area, radius, ink, 2.f * static_cast<float>(dpi ? dpi : 96) / 96.f);
}

void Canvas::attach(HWND control) {
    if (attached_ == control) return;
    if (attached_) RemoveWindowSubclass(attached_, watch, reinterpret_cast<UINT_PTR>(this));
    attached_ = control && SetWindowSubclass(control, watch, reinterpret_cast<UINT_PTR>(this),
                                             reinterpret_cast<DWORD_PTR>(this)) ? control : nullptr;
}

LRESULT CALLBACK Canvas::watch(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data) {
    auto* self = reinterpret_cast<Canvas*>(data);
    if ((message == WM_SHOWWINDOW && !wParam) || message == WM_DESTROY) self->release();
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, watch, id);
        self->attached_ = nullptr;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
}
