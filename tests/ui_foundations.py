"""U0 journey: chrome=classic keeps the Phase 8 menus and colours; chrome=new takes
the token colours and, from U1, has no menu bar; both follow theme changes live. Synthetic data.

Runs on a separate desktop of the interactive window station: PrintWindow with
PW_RENDERFULLCONTENT reads real pixels there, and fails on a private station."""

import ctypes as C
from ctypes import wintypes as W
import json
import sys
from pathlib import Path

from capture import (EDITOR, WM_COMMAND, Harness, bind, get_item, get_menu, get_menu_count, get_menu_state,
                     get_rect, menu_string, send, state, user, window)

gdi = C.WinDLL("gdi32", use_last_error=True)
print_window = bind(user, "PrintWindow", W.BOOL, window, W.HDC, W.UINT)
get_dc = bind(user, "GetDC", W.HDC, window)
release_dc = bind(user, "ReleaseDC", C.c_int, window, W.HDC)
client_rect = bind(user, "GetClientRect", W.BOOL, window, C.POINTER(W.RECT))
create_dc = bind(gdi, "CreateCompatibleDC", W.HDC, W.HDC)
create_bitmap = bind(gdi, "CreateCompatibleBitmap", W.HBITMAP, W.HDC, C.c_int, C.c_int)
select = bind(gdi, "SelectObject", W.HGDIOBJ, W.HDC, W.HGDIOBJ)
delete_object = bind(gdi, "DeleteObject", W.BOOL, W.HGDIOBJ)
delete_dc = bind(gdi, "DeleteDC", W.BOOL, W.HDC)
get_pixel = bind(gdi, "GetPixel", W.DWORD, W.HDC, C.c_int, C.c_int)
advapi = C.WinDLL("advapi32")
reg_get = bind(advapi, "RegGetValueW", W.LONG, W.HKEY, W.LPCWSTR, W.LPCWSTR, W.DWORD, C.c_void_p, C.c_void_p,
               C.POINTER(W.DWORD))

TITLE = 102
WM_SETTINGCHANGE = 0x001A
SYSTEM_THEME, LIGHT_THEME, DARK_THEME = 226, 227, 228
MF_CHECKED = 0x0008
PW_CLIENTONLY, PW_RENDERFULLCONTENT = 1, 2
CLASSIC_MENUS = ["&File", "&Edit", "&Library", "&View", "F&ormat", "&Study"]
# (chrome, paper) as 0xRRGGBB: classic is Phase 8, new is the token table.
EXPECTED = {
    ("classic", "light"): (0xF0EEE7, 0xFAF8F1),
    ("classic", "dark"): (0x191A18, 0x20211F),
    ("new", "light"): (0xECEAE2, 0xFFFDF7),
    ("new", "dark"): (0x1B1C1A, 0x232422),
}


def rgb(colorref):
    return ((colorref & 0xFF) << 16) | (colorref & 0xFF00) | ((colorref >> 16) & 0xFF)


def printed_pixel(control, x_from_right, y, from_left=False):
    """Asks the control to paint itself into a bitmap and reads one pixel."""
    area = W.RECT()
    client_rect(control, C.byref(area))
    screen = get_dc(None)
    dc = create_dc(screen)
    bitmap = create_bitmap(screen, area.right, area.bottom)
    release_dc(None, screen)
    old = select(dc, bitmap)
    try:
        assert print_window(control, dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT), "PrintWindow"
        return rgb(get_pixel(dc, x_from_right if from_left else area.right - x_from_right, y))
    finally:
        select(dc, old)
        delete_object(bitmap)
        delete_dc(dc)


def colours(frame, style="classic"):
    # chrome=new paints its own title bar (U1), left of the app icon; classic paints behind the title.
    chrome = printed_pixel(frame, 4, 4, True) if style == "new" else printed_pixel(get_item(frame, TITLE), 3, 3)
    return chrome, printed_pixel(get_item(frame, EDITOR), 6, 6)


def menus(frame):
    bar = get_menu(frame)
    titles = []
    for i in range(get_menu_count(bar)):
        buffer = C.create_unicode_buffer(64)
        menu_string(bar, i, buffer, 64, 0x400)
        titles.append(buffer.value)
    return bar, titles


def system_light():
    value = W.DWORD(1)
    size = W.DWORD(4)
    reg_get(0x80000001, r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize", "AppsUseLightTheme",
            0x10, None, C.byref(value), C.byref(size))
    return value.value != 0


def journey(h, style, results):
    if style == "new":
        h.library.mkdir(parents=True, exist_ok=True)
        (h.library / "writing.ini").write_text("[Editor]\nchrome=new\nwelcomed=1\n", encoding="utf-16")
    app = h.launch()
    frame = h.frame(app)
    state(frame, "New note")
    bar, titles = menus(frame)
    if style == "new":
        assert not bar, f"new: no menu bar from U1, found {titles}"
    else:
        assert titles == CLASSIC_MENUS, f"{style}: menus {titles}"
    seen = {}
    for scheme, command in (("light", LIGHT_THEME), ("dark", DARK_THEME), ("light", LIGHT_THEME)):
        send(frame, WM_COMMAND, command, 0)
        if bar:
            assert get_menu_state(bar, command, 0) & MF_CHECKED, f"{style}: {scheme} is checked"
        chrome, paper = colours(frame, style)
        expected = EXPECTED[(style, scheme)]
        assert (chrome, paper) == expected, (f"{style} {scheme}: chrome {chrome:06X} paper {paper:06X}, "
                                             f"expected {expected[0]:06X} {expected[1]:06X}")
        seen[scheme] = dict(chrome=f"#{chrome:06X}", paper=f"#{paper:06X}")
    # Follow Windows: a settings broadcast re-resolves the scheme without a restart.
    send(frame, WM_COMMAND, SYSTEM_THEME, 0)
    send(frame, WM_SETTINGCHANGE, 0, 0)
    scheme = "light" if system_light() else "dark"
    assert colours(frame, style) == EXPECTED[(style, scheme)], f"{style}: follows the system ({scheme})"
    seen["system"] = scheme
    h.close(app, frame)
    results[style] = seen
    print(f"chrome={style}: {'no menu bar' if style == 'new' else 'menus unchanged'}, light {seen['light']}, dark {seen['dark']}, follows system ({scheme})")


def main():
    # An optional third argument picks styles, e.g. "classic" for the shipped Phase 8 build.
    exe, evidence = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    styles = sys.argv[3].split(",") if len(sys.argv) > 3 else ["classic", "new"]
    results = {}
    for style in styles:
        with Harness(exe, evidence / style, interactive_station=True, clipboard_free=True) as h:
            journey(h, style, results)
    (evidence / "ui-foundations.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("U0 chrome flag journey passed.")


if __name__ == "__main__":
    main()
