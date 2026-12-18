#include "surface.h"
#include "resource.h"
#include "text.h"

#include <oleacc.h>
#include <richedit.h>
#include <tom.h>
#include <algorithm>
#include <cwchar>

namespace paperly {
namespace {
int CALLBACK collectFace(const LOGFONTW* face, const TEXTMETRICW*, DWORD, LPARAM param) {
    const auto list = reinterpret_cast<HWND>(param);
    const auto name = reinterpret_cast<LPARAM>(face->lfFaceName);
    if (*face->lfFaceName != L'@' && SendMessageW(list, CB_FINDSTRINGEXACT, -1, name) == CB_ERR)
        SendMessageW(list, CB_ADDSTRING, 0, name);
    return 1;
}

HFONT createFace(HWND window, const wchar_t* name, int size) {
    return CreateFontW(-MulDiv(size, GetDpiForWindow(window), 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, name);
}

bool available(const std::wstring& name) {
    const auto dc = GetDC(nullptr);
    const auto font = createFace(GetDesktopWindow(), name.c_str(), 18);
    const auto old = SelectObject(dc, font);
    wchar_t actual[LF_FACESIZE]{};
    GetTextFaceW(dc, LF_FACESIZE, actual);
    SelectObject(dc, old);
    DeleteObject(font);
    ReleaseDC(nullptr, dc);
    return _wcsicmp(name.c_str(), actual) == 0;
}

struct Picker {
    std::wstring& value;
    HFONT sample{}, code{};
    ~Picker() {
        if (sample) DeleteObject(sample);
        if (code) DeleteObject(code);
    }
};

INT_PTR CALLBACK settings(HWND dialog, UINT message, WPARAM command, LPARAM param) {
    if (message == WM_INITDIALOG) SetWindowLongPtrW(dialog, DWLP_USER, param);
    auto* picker = reinterpret_cast<Picker*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!picker) return FALSE;
    const auto list = GetDlgItem(dialog, IDC_FACE);
    if (message == WM_INITDIALOG) {
        if (!list) {
            SendDlgItemMessageW(dialog, IDC_SOURCE, EM_SETLIMITTEXT, 2048, 0);
            SetDlgItemTextW(dialog, IDC_SOURCE, picker->value.c_str());
            return TRUE;
        }
        LOGFONTW query{};
        query.lfCharSet = DEFAULT_CHARSET;
        const auto dc = GetDC(dialog);
        EnumFontFamiliesExW(dc, &query, collectFace, reinterpret_cast<LPARAM>(list), 0);
        ReleaseDC(dialog, dc);
        if (SendMessageW(list, CB_SELECTSTRING, -1, reinterpret_cast<LPARAM>(picker->value.c_str())) == CB_ERR)
            SendMessageW(list, CB_SETCURSEL, 0, 0);
        picker->code = createFace(dialog, L"Consolas", 15);
        SendDlgItemMessageW(dialog, IDC_CODE_SAMPLE, WM_SETFONT, reinterpret_cast<WPARAM>(picker->code), TRUE);
        SetDlgItemTextW(dialog, IDC_SAMPLE, L"The first rain reached the garden.\nआज की डायरी • Café 123");
    }
    if (list && (message == WM_INITDIALOG || (message == WM_COMMAND && LOWORD(command) == IDC_FACE &&
                                               HIWORD(command) == CBN_SELCHANGE))) {
        wchar_t name[LF_FACESIZE]{};
        GetWindowTextW(list, name, LF_FACESIZE);
        const auto font = createFace(dialog, name, 20);
        SendDlgItemMessageW(dialog, IDC_SAMPLE, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        if (picker->sample) DeleteObject(picker->sample);
        picker->sample = font;
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(command) == IDOK) {
        wchar_t text[2049]{};
        GetDlgItemTextW(dialog, list ? IDC_FACE : IDC_SOURCE, text, 2049);
        if (list && !*text) return TRUE;
        picker->value = text;
    } else if (LOWORD(command) != IDCANCEL) return FALSE;
    EndDialog(dialog, LOWORD(command));
    return TRUE;
}

int bodySize(Face face) {
    return face == Face::reading ? 17 : face == Face::mono ? 15 : 20;
}

int lineHeight(Role role, Face face) {
    switch (role) {
    case Role::title: return 44;
    case Role::heading2: return 36;
    case Role::heading3: return 32;
    case Role::code: return 22;
    default: return bodySize(face) * 3 / 2 + 1;
    }
}

void applyBlock(HWND editor, const Surface& surface, BlockStyle style, bool defaults = false) {
    const auto role = style.role;
    const bool list = role == Role::list, code = role == Role::code;
    const bool title = role == Role::title;
    const bool heading = title || role == Role::heading2 || role == Role::heading3;
    const auto face = surface.substituted ? Face::reading : surface.appearance.face;
    const int size = code ? 15 : title ? 30 : role == Role::heading2 ? 24 : role == Role::heading3 ? 21 : bodySize(face);
    const auto name = code ? L"Consolas" : title && surface.appearance.cursive ? L"Segoe Script" :
                      heading ? L"Segoe UI" : surface.body.c_str();
    CHARFORMAT2W font{};
    font.cbSize = sizeof(font);
    font.dwMask = CFM_FACE | CFM_SIZE | CFM_BOLD | CFM_ITALIC | CFM_COLOR | CFM_BACKCOLOR | CFM_UNDERLINE;
    font.dwEffects = heading && !(title && surface.appearance.cursive) ? CFE_BOLD : 0;
    if (role == Role::quote) font.dwEffects |= CFE_ITALIC;
    font.yHeight = size * 15;
    font.crTextColor = surface.ink;
    font.crBackColor = code && !surface.contrast ? (surface.dark ? RGB(48,50,51) : RGB(230,232,233)) : surface.paper;
    lstrcpynW(font.szFaceName, name, LF_FACESIZE);
    if (defaults) SendMessageW(editor, EM_SETCHARFORMAT, SCF_DEFAULT, reinterpret_cast<LPARAM>(&font));
    SendMessageW(editor, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&font));

    constexpr WORD align[] = {PFA_LEFT, PFA_CENTER, PFA_RIGHT, PFA_JUSTIFY};
    PARAFORMAT2 para{};
    para.cbSize = sizeof(para);
    para.dwMask = PFM_ALIGNMENT | PFM_NUMBERING | PFM_STARTINDENT | PFM_OFFSET | PFM_LINESPACING | PFM_TABSTOPS;
    para.wAlignment = align[static_cast<int>(style.alignment)];
    para.wNumbering = list ? PFN_BULLET : 0;
    para.dxStartIndent = 15 * (list ? 8 + 24 * style.depth : role == Role::quote ? 28 : code ? 12 : 8);
    para.dxOffset = list ? 300 : 0;
    para.bLineSpacingRule = 3; // At least this high. Fallback glyphs can extend the line.
    para.dyLineSpacing = lineHeight(role, face) * 15;
    para.cTabCount = MAX_TAB_STOPS;
    // Consolas has an advance of 0.55 em. Rich Edit tab stops use twips.
    const int tab = code || face == Face::mono ? 495 : 720;
    for (int i = 0; i < MAX_TAB_STOPS; ++i) para.rgxTabs[i] = (i + 1) * tab;
    SendMessageW(editor, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&para));
}
}

bool pickFont(HWND owner, std::wstring& family) {
    Picker picker{family};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_PERSONAL), owner, settings,
                           reinterpret_cast<LPARAM>(&picker)) == IDOK;
}

bool editSource(HWND owner, std::wstring& value) {
    Picker picker{value};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_SOURCE), owner, settings,
                           reinterpret_cast<LPARAM>(&picker)) == IDOK;
}

void nameControl(HWND control, const wchar_t* name) {
    IAccPropServices* properties{};
    if (SUCCEEDED(CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_IAccPropServices, reinterpret_cast<void**>(&properties)))) {
        properties->SetHwndPropStr(control, OBJID_CLIENT, CHILDID_SELF, PROPID_ACC_NAME, name);
        properties->Release();
    }
}

int topAnchor(HWND editor) {
    const auto line = SendMessageW(editor, EM_GETFIRSTVISIBLELINE, 0, 0);
    return static_cast<int>(SendMessageW(editor, EM_LINEINDEX, line, 0));
}

void restoreAnchor(HWND editor, int anchor) {
    if (anchor < 0) return;
    const auto line = SendMessageW(editor, EM_EXLINEFROMCHAR, 0, anchor);
    SendMessageW(editor, EM_LINESCROLL, 0, line - SendMessageW(editor, EM_GETFIRSTVISIBLELINE, 0, 0));
}

void Surface::resolve(const Appearance& value, bool night, bool highContrast) {
    appearance = value;
    dark = night;
    contrast = highContrast;
    body = value.face == Face::handwriting ? L"Segoe Print" : value.face == Face::mono ? L"Consolas" :
           value.face == Face::personal ? fromUtf8(value.family) : L"Segoe UI";
    substituted = value.face == Face::personal && !available(body);
    if (substituted) body = L"Segoe UI";
    paper = contrast ? GetSysColor(COLOR_WINDOW) : dark ? RGB(32,33,31) : RGB(250,248,241);
    rule = dark ? RGB(61,65,59) : RGB(216,216,204);
    constexpr COLORREF day[] = {RGB(34,36,31), RGB(22,73,133), RGB(25,88,60), RGB(110,47,95)};
    constexpr COLORREF nightInk[] = {RGB(242,239,230), RGB(166,212,255), RGB(158,224,184), RGB(247,186,227)};
    ink = contrast ? GetSysColor(COLOR_WINDOWTEXT) : (dark ? nightInk : day)[static_cast<int>(value.ink)];
}

void Surface::prepare(HWND editor) const {
    // Set the default run on the empty control before streaming a large document.
    SendMessageW(editor, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L""));
    applyBlock(editor, *this, {}, true);
}

void Surface::project(HWND editor, const EditorDocument& doc, std::size_t first, std::size_t last, bool fresh) const {
    const auto& styles = doc.styles();
    if (styles.empty() || first >= styles.size()) return;
    last = std::min(last, styles.size() - 1);
    CHARRANGE selection{};
    SendMessageW(editor, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    const int anchor = topAnchor(editor);
    const auto options = SendMessageW(editor, EM_GETLANGOPTIONS, 0, 0);
    SendMessageW(editor, WM_SETREDRAW, FALSE, 0);
    SendMessageW(editor, EM_SETLANGOPTIONS, 0, options & ~IMF_AUTOFONT);
    // One native operation per run, including a single run for a large plain note.
    for (auto i = first; i <= last;) {
        const auto begin = doc.start(i);
        const auto style = styles[i++];
        while (i <= last && styles[i] == style) ++i;
        if (fresh && style == BlockStyle{}) continue;
        const int end = i == styles.size() ? -1 : doc.start(i) - 1;
        SendMessageW(editor, EM_SETSEL, begin, end);
        applyBlock(editor, *this, style);
    }
    for (const auto& span : doc.spans()) {
        const int begin = std::max(span.start, doc.start(first));
        const int end = std::min(span.end, doc.start(last + 1));
        if (begin >= end) continue;
        CHARFORMAT2W format{};
        format.cbSize = sizeof(format);
        switch (span.kind) {
        case SpanKind::strong: format.dwMask = format.dwEffects = CFM_BOLD; break;
        case SpanKind::emphasis: format.dwMask = format.dwEffects = CFM_ITALIC; break;
        case SpanKind::link: format.dwMask = format.dwEffects = CFM_UNDERLINE; break;
        case SpanKind::highlight:
            if (contrast) format.dwMask = format.dwEffects = CFM_UNDERLINE;
            else {
                format.dwMask = CFM_BACKCOLOR;
                format.crBackColor = dark ? RGB(95,73,14) : RGB(255,225,124);
            }
            break;
        }
        SendMessageW(editor, EM_SETSEL, begin, end);
        SendMessageW(editor, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
    }
    SendMessageW(editor, EM_SETLANGOPTIONS, 0, options);
    SendMessageW(editor, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    restoreAnchor(editor, anchor);
    SendMessageW(editor, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(editor, nullptr, TRUE);
}

void Surface::draw(HWND editor, const EditorDocument& doc, HDC target) const {
    if (!appearance.ruled || contrast || doc.styles().empty()) return;
    RECT area{};
    GetClientRect(editor, &area);
    const auto dc = target ? target : GetDC(editor);
    if (!dc) return;
    const auto previous = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCPenColor(dc, rule);
    const int dpi = static_cast<int>(GetDpiForWindow(editor));
    const auto pixels = [&](int dip) { return std::max(1, MulDiv(dip * zoom, dpi, 9600)); };
    const auto stroke = [&](int y) {
        MoveToEx(dc, 0, y, nullptr);
        LineTo(dc, area.right, y);
    };
    IUnknown* ole{};
    ITextDocument* layout{};
    if (SendMessageW(editor, EM_GETOLEINTERFACE, 0, reinterpret_cast<LPARAM>(&ole)) && ole) {
        // IID_ITextDocument is declared by tom.h but absent from MinGW's libuuid.
        constexpr IID textDocumentId{0x8cc497c0, 0xa1df, 0x11ce, {0x80,0x98,0,0xaa,0,0x47,0xbe,0x5d}};
        ole->QueryInterface(textDocumentId, reinterpret_cast<void**>(&layout));
        ole->Release();
    }
    const auto face = substituted ? Face::reading : appearance.face;
    const int step = pixels(lineHeight(Role::paragraph, face));
    auto line = SendMessageW(editor, EM_GETFIRSTVISIBLELINE, 0, 0);
    int bottom = 0;
    for (int i = 0; i <= area.bottom; ++i, ++line) {
        const int offset = static_cast<int>(SendMessageW(editor, EM_LINEINDEX, line, 0));
        if (offset < 0) break;
        POINTL point{};
        SendMessageW(editor, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&point), offset);
        if (point.y >= area.bottom) break;
        const auto role = doc.styles()[doc.blockAt(offset)].role;
        const auto next = SendMessageW(editor, EM_LINEINDEX, line + 1, 0);
        POINTL edge{};
        if (next >= 0) SendMessageW(editor, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&edge), next);
        bottom = edge.y > point.y ? edge.y : point.y + pixels(lineHeight(role, face));
        int y = bottom - 1;
        ITextRange* range{};
        if (layout && SUCCEEDED(layout->Range(offset, offset, &range)) && range) {
            LONG x{}, baseline{}, descent{};
            if (range->GetPoint(tomStart | tomClientCoord | TA_BASELINE, &x, &baseline) == S_OK &&
                range->GetPoint(tomStart | tomClientCoord | TA_BOTTOM, &x, &descent) == S_OK &&
                baseline > point.y && descent >= baseline) {
                if (next < 0) bottom = std::max(bottom, static_cast<int>(descent));
                y = std::min(bottom - 1, static_cast<int>(descent));
            }
            range->Release();
        }
        if (role != Role::code) stroke(y);
        if (bottom >= area.bottom) break;
    }
    for (int y = bottom + step - 1; y < area.bottom; y += step) stroke(y);
    if (layout) layout->Release();
    SelectObject(dc, previous);
    if (!target) ReleaseDC(editor, dc);
}
}
