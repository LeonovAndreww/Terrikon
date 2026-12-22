#!/usr/bin/env python3
"""Check the wingdi draw path with a cropped bitmap and a fixed HWND."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SOURCE = (Path(__file__).resolve().parents[2]
          / "modules/video_output/win32/wingdi.c").read_text()

definition = "static void Display(vout_display_t *vd, picture_t *picture)"
display = SOURCE[SOURCE.index(definition):SOURCE.index("\nstatic int Init(", SOURCE.index(definition))]
start = SOURCE.index("static bool CopyVisibleRegion(")
copy = SOURCE[start:SOURCE.index("static void Prepare(", start)]
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef int HWND, HDC, HBITMAP, HGDIOBJ, BOOL;
#undef NULL
#define NULL 0
#define HGDI_ERROR (-1)
#define COLORONCOLOR 1
#define SRCCOPY 1
#define VLC_UNUSED(x) ((void)(x))
#define msg_Dbg(...) (++logs)
typedef struct { long left, top, right, bottom; } RECT;
typedef struct { int x, y; unsigned width, height; } vout_display_place_t;
typedef struct { unsigned i_visible_width, i_visible_height, i_x_offset, i_y_offset; } video_format_t;
typedef struct {
    void *video_wnd;
    bool frame_ready, blit_logged, blit_ok;
    BOOL blit_client_valid;
    RECT blit_client;
    vout_display_place_t blit_place;
    int off_dc, off_bitmap;
    struct { struct { int biWidth, biHeight; } bmiHeader; } bmiInfo;
} vout_display_sys_t;
typedef struct {
    vout_display_sys_t *sys;
    const video_format_t *source;
    vout_display_place_t *place;
} vout_display_t;
typedef struct { int unused; } picture_t;
typedef struct {
    uint8_t *p_pixels;
    int i_lines, i_pitch, i_pixel_pitch, i_visible_lines, i_visible_pitch;
} plane_t;
static unsigned logs;
static BOOL result = 1;
static int bitmap = 9;
static int source_x, source_y, source_w, source_h;

static HWND CommonVideoHWND(void *wnd) { (void)wnd; return 1; }
static HDC GetDC(HWND hwnd) { assert(hwnd == 1); return 2; }
static BOOL GetClientRect(HWND hwnd, RECT *client)
{ assert(hwnd == 1); *client = (RECT){0,0,800,480}; return 1; }
static void ReleaseDC(HWND hwnd, HDC hdc) { assert(hwnd == 1 && hdc == 2); }
static HGDIOBJ SelectObject(HDC dc, HBITMAP new_bitmap)
{ assert(dc == 3); int old = bitmap; bitmap = new_bitmap; return old; }
static int EqualRect(const RECT *a, const RECT *b) { return !memcmp(a,b,sizeof(*a)); }
static void video_format_ApplyRotation(video_format_t *dest, const video_format_t *source)
{ *dest = *source; }
static int SetStretchBltMode(HDC dc, int mode) { (void)dc; (void)mode; return 1; }

static BOOL StretchBlt(HDC dc, int x, int y, int w, int h, HDC src,
                       int sx, int sy, int sw, int sh, unsigned flags)
{
    (void)x; (void)y; (void)w; (void)h; (void)flags;
    assert(dc == 2 && src == 3 && bitmap == 4);
    source_x = sx; source_y = sy; source_w = sw; source_h = sh;
    return result;
}
static BOOL BitBlt(HDC dc, int x, int y, int w, int h, HDC src,
                    int sx, int sy, unsigned flags)
{ return StretchBlt(dc,x,y,w,h,src,sx,sy,w,h,flags); }

DISPLAY
COPY

static void check_pixels(void)
{
    uint8_t source[3][12];
    uint8_t target[2][12];
    for (unsigned y = 0; y < 3; ++y)
        for (unsigned x = 0; x < 12; ++x)
            source[y][x] = y * 20 + x;
    memset(target, 0xff, sizeof(target));
    plane_t src = { .p_pixels = source[0], .i_lines = 3, .i_pitch = 12, .i_pixel_pitch = 3 };
    plane_t dst = { .p_pixels = target[0], .i_lines = 2, .i_pitch = 12, .i_pixel_pitch = 3,
                    .i_visible_lines = 2, .i_visible_pitch = 9 };
    video_format_t crop = {3, 2, 1, 1};
    assert(CopyVisibleRegion(&dst, &src, &crop));
    for (unsigned row = 0; row < 2; ++row) {
        assert(!memcmp(target[row], source[row + 1] + 3, 9));
        assert(target[row][9] == 0xff && target[row][11] == 0xff);
    }
    crop.i_x_offset = 2;
    assert(!CopyVisibleRegion(&dst, &src, &crop));
}

int main(void)
{
    check_pixels();
    vout_display_sys_t sys = {.frame_ready = true, .off_dc = 3, .off_bitmap = 4,
                              .bmiInfo.bmiHeader = {640, -400}};
    video_format_t source = {640, 400, 16, 20};
    vout_display_place_t place = {0, 0, 800, 480};
    vout_display_t vd = {&sys, &source, &place};

    Display(&vd, NULL);
    assert(source_x == 0 && source_y == 0 && source_w == 640 && source_h == 400);
    assert(logs == 1 && bitmap == 9);
    Display(&vd, NULL);
    assert(logs == 1);
    result = 0;
    Display(&vd, NULL);
    assert(logs == 2);
    result = 1;
    Display(&vd, NULL);
    assert(logs == 3);
    place.width = 640;
    place.height = 400;
    Display(&vd, NULL);
    assert(source_x == 0 && source_y == 0 && source_w == 640 && source_h == 400);
    assert(logs == 4 && bitmap == 9);
}
"""

with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / "blit.c"
    source.write_text(fixture.replace("\nDISPLAY\n", "\n" + display + "\n")
                      .replace("\nCOPY\n", "\n" + copy + "\n"))
    test = source.with_suffix("")
    subprocess.run(shlex.split(os.environ.get("CC", "cc"))
                   + ["-std=c11", str(source), "-o", str(test)], check=True)
    subprocess.run([str(test)], check=True)
