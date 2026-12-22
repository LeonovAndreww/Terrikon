/*****************************************************************************
 * wingdi.c : Win32 / WinCE GDI video output plugin for vlc
 *****************************************************************************
 * Copyright (C) 2002-2009 VLC authors and VideoLAN
 *
 * Authors: Gildas Bazin <gbazin@videolan.org>
 *          Samuel Hocevar <sam@zoy.org>
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

/*****************************************************************************
 * Preamble
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif
#include <assert.h>

#include <vlc_common.h>
#include <limits.h>
#include <vlc_plugin.h>
#include <vlc_vout_display.h>

#include <windows.h>

#include "common.h"
#include "../../video_chroma/copy.h"

/*****************************************************************************
 * Module descriptor
 *****************************************************************************/
static int  Open (vout_display_t *,
                  video_format_t *, vlc_video_context *);
static void Close(vout_display_t *);

vlc_module_begin ()
    set_subcategory(SUBCAT_VIDEO_VOUT)
    set_shortname("GDI")
    set_description(N_("Windows GDI video output"))
    set_callback_display(Open, 110)
vlc_module_end ()


/*****************************************************************************
 * Local prototypes
 *****************************************************************************/
typedef struct vout_display_sys_t
{
    struct event_thread_t    *video_wnd;
    bool                     place_changed;
    bool                     frame_ready;
    bool                     blit_logged, blit_ok;
    BOOL                     blit_client_valid;
    RECT                     blit_client;
    vout_display_place_t     blit_place;

    /* Our offscreen bitmap and its framebuffer */
    HDC        off_dc;
    HBITMAP    off_bitmap;

    plane_t    pic_buf;

    BITMAPINFO bmiInfo;
} vout_display_sys_t;

static void           Display(vout_display_t *, picture_t *);

static int            Init(vout_display_t *, video_format_t *);
static void           Clean(vout_display_t *);

static bool ChangeSize(vout_display_t *vd, HDC hdc)
{
    // clear the background, even if creating the writable buffer fails
    RECT display = {
        .left   = 0,
        .right  = vd->cfg->display.width,
        .top    = 0,
        .bottom = vd->cfg->display.height,
    };
    return FillRect(hdc, &display, GetStockObject(BLACK_BRUSH)) == 0;
}

static bool ChangePlace(vout_display_t *vd, HDC hdc, const video_format_t *source)
{
    vout_display_sys_t *sys = vd->sys;
    const unsigned width = source->i_visible_width, height = source->i_visible_height;
    if (width == 0 || height == 0 || width > INT_MAX || height > INT_MAX)
        return true;

    BITMAPINFOHEADER *bih = &sys->bmiInfo.bmiHeader;
    if (sys->off_bitmap == NULL || bih->biWidth != (LONG)width || bih->biHeight != -(LONG)height)
    {
        const unsigned bytes = (bih->biBitCount + 7) / 8;
        const uint64_t visible = (uint64_t)width * bytes;
        const uint64_t pitch = (visible + 3) & ~UINT64_C(3);
        if (pitch > INT_MAX)
            return true;
        BITMAPINFO info = sys->bmiInfo;
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -(LONG)height;
        void *pixels;
        HBITMAP bitmap = CreateDIBSection(hdc, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
        if (bitmap == NULL)
            return true;
        if (sys->off_bitmap)
            DeleteObject(sys->off_bitmap);
        sys->off_bitmap = bitmap;
        sys->bmiInfo = info;
        sys->pic_buf.p_pixels = pixels;
        sys->pic_buf.i_pixel_pitch = bytes;
        sys->pic_buf.i_visible_pitch = visible;
        sys->pic_buf.i_pitch = pitch;
        sys->pic_buf.i_lines = sys->pic_buf.i_visible_lines = height;
    }
    const vout_display_place_t *place = vd->place;
    msg_Dbg(vd, "GDI picture destination (client pixels): %d,%d %ux%u; display %ux%u",
            place->x, place->y, place->width, place->height,
            vd->cfg->display.width, vd->cfg->display.height);
    return false;
}

static bool CopyVisibleRegion(plane_t *dst, const plane_t *src, const video_format_t *crop)
{
    if (src->p_pixels == NULL || src->i_pitch <= 0 || src->i_lines <= 0 ||
        src->i_pixel_pitch != dst->i_pixel_pitch)
        return false;

    const uint64_t left = (uint64_t)crop->i_x_offset * dst->i_pixel_pitch;
    const uint64_t right = left + dst->i_visible_pitch;
    const uint64_t bottom = (uint64_t)crop->i_y_offset + dst->i_visible_lines;
    if (right > (unsigned)src->i_pitch || bottom > (unsigned)src->i_lines)
        return false;

    const uint8_t *in = src->p_pixels + (size_t)crop->i_y_offset * src->i_pitch + left;
    for (int line = 0; line < dst->i_visible_lines; ++line)
        memcpy(dst->p_pixels + (size_t)line * dst->i_pitch,
               in + (size_t)line * src->i_pitch, dst->i_visible_pitch);
    return true;
}

static void Prepare(vout_display_t *vd, picture_t *picture,
                    const struct vlc_render_subpicture *subpic,
                    vlc_tick_t date)
{
    VLC_UNUSED(subpic);
    VLC_UNUSED(date);
    vout_display_sys_t *sys = vd->sys;
    sys->frame_ready = false;

    video_format_t crop;
    video_format_ApplyRotation(&crop, vd->source);
    if (crop.i_visible_width > INT_MAX || crop.i_visible_height > INT_MAX)
        return;
    if (sys->place_changed || sys->bmiInfo.bmiHeader.biWidth != (LONG)crop.i_visible_width ||
        sys->bmiInfo.bmiHeader.biHeight != -(LONG)crop.i_visible_height)
    {
        HWND hwnd = CommonVideoHWND(sys->video_wnd);
        HDC hdc = hwnd ? GetDC(hwnd) : NULL;
        if (!hdc)
            return;
        bool err = sys->place_changed && ChangeSize(vd, hdc);
        err |= ChangePlace(vd, hdc, &crop);
        ReleaseDC(hwnd, hdc);
        if (err)
            return;
        sys->place_changed = false;
    }

    // The DIB begins at the visible crop, not the decoded frame origin.
    sys->frame_ready = CopyVisibleRegion(&sys->pic_buf, picture->p, &crop);
}

static int SetDisplaySize(vout_display_t *vd, unsigned width, unsigned height)
{
    VLC_UNUSED(width); VLC_UNUSED(height);
    vout_display_sys_t *sys = vd->sys;
    CommonDisplaySizeChanged(sys->video_wnd);
    return VLC_SUCCESS;
}

static int PlacementChanged(vout_display_t *vd, const vout_display_place_t *place)
{
    vout_display_sys_t *sys = vd->sys;
    VLC_UNUSED(place);
    sys->place_changed = true;
    return VLC_SUCCESS;
}

static const struct vlc_display_operations ops = {
    .close = Close,
    .prepare = Prepare,
    .display = Display,
    .set_display_size = SetDisplaySize,
    .video_place_changed = PlacementChanged,
};

/* */
static int Open(vout_display_t *vd,
                video_format_t *fmtp, vlc_video_context *context)
{
    VLC_UNUSED(context);
    vout_display_sys_t *sys;

    if ( !vd->obj.force && vd->source->projection_mode != PROJECTION_MODE_RECTANGULAR)
        return VLC_EGENERIC; /* let a module who can handle it do it */

    vd->sys = sys = calloc(1, sizeof(*sys));
    if (!sys)
        return VLC_ENOMEM;

    if (CommonWindowInit(vd, &sys->video_wnd, false))
        goto error;

    /* */
    if (Init(vd, fmtp))
        goto error;

    vlc_window_SetTitle(vd->cfg->window, VOUT_TITLE " (WinGDI output)");

    /* */
    vd->ops = &ops;
    return VLC_SUCCESS;

error:
    Close(vd);
    return VLC_EGENERIC;
}

/* */
static void Close(vout_display_t *vd)
{
    vout_display_sys_t *sys = vd->sys;

    Clean(vd);

    CommonWindowClean(sys->video_wnd);

    free(sys);
}

static void Display(vout_display_t *vd, picture_t *picture)
{
    vout_display_sys_t *sys = vd->sys;
    VLC_UNUSED(picture);
    if (!sys->frame_ready)
        return;

    const HWND hwnd = CommonVideoHWND(sys->video_wnd);
    HDC hdc = hwnd ? GetDC(hwnd) : NULL;
    if (!hdc)
        return;
    RECT client = { 0 };
    const BOOL client_valid = GetClientRect(hwnd, &client);

    HGDIOBJ previous = SelectObject(sys->off_dc, sys->off_bitmap);
    if (!previous || previous == HGDI_ERROR)
    {
        ReleaseDC(hwnd, hdc);
        return;
    }
    const unsigned width = sys->bmiInfo.bmiHeader.biWidth;
    const unsigned height = -sys->bmiInfo.bmiHeader.biHeight;

    const vout_display_place_t *place = vd->place;
    const bool stretched = place->width != width || place->height != height;
    BOOL ok;
    if (stretched) {
        SetStretchBltMode(hdc, COLORONCOLOR);

        ok = StretchBlt(hdc, place->x, place->y, place->width, place->height,
                        sys->off_dc, 0, 0, width, height, SRCCOPY);
    } else {
        ok = BitBlt(hdc, place->x, place->y, place->width, place->height,
                    sys->off_dc, 0, 0, SRCCOPY);
    }

    SelectObject(sys->off_dc, previous);
    ReleaseDC(hwnd, hdc);

    const vout_display_place_t *last = &sys->blit_place;
    if (!sys->blit_logged || !!ok != sys->blit_ok || client_valid != sys->blit_client_valid ||
        (client_valid && !EqualRect(&client, &sys->blit_client)) ||
        last->x != place->x || last->y != place->y ||
        last->width != place->width || last->height != place->height)
    {
        msg_Dbg(vd, "GDI blit %s: destination %d,%d %ux%u; HWND client %ldx%ld (valid=%d); result=%d",
                stretched ? "StretchBlt" : "BitBlt", place->x, place->y, place->width,
                place->height, client.right - client.left, client.bottom - client.top,
                !!client_valid, !!ok);
        sys->blit_logged = true;
        sys->blit_ok = !!ok;
        sys->blit_client_valid = client_valid;
        sys->blit_client = client;
        sys->blit_place = *place;
    }
}

static int Init(vout_display_t *vd, video_format_t *fmt)
{
    vout_display_sys_t *sys = vd->sys;

    /* Initialize an offscreen bitmap for direct buffer operations. */

    /* */
    HWND hwnd = CommonVideoHWND(sys->video_wnd);
    HDC window_dc = hwnd ? GetDC(hwnd) : NULL;
    if (!window_dc)
        return VLC_EGENERIC;

    /* */
    int i_depth = GetDeviceCaps(window_dc, PLANES) *
                  GetDeviceCaps(window_dc, BITSPIXEL);

    video_format_TransformTo(fmt, ORIENT_NORMAL);

    if (i_depth == 8)
        /*
         * We don't handle 256 color palettes, so let BitBlt()/StretchBlt()
         * perform the conversion to 256 color palettes for us.
         */
        i_depth = 24;

    /* */
    msg_Dbg(vd, "GDI depth is %i", i_depth);
    switch (i_depth) {
    case 16:
        fmt->i_chroma = VLC_CODEC_RGB555LE;
        break;
    case 24:
        fmt->i_chroma = VLC_CODEC_RGB24;
        break;
    case 32:
        if (vd->source->i_chroma == VLC_CODEC_BGRA)
            fmt->i_chroma = VLC_CODEC_BGRA;
        else
            fmt->i_chroma = VLC_CODEC_BGRX;
        break;
    default:
        msg_Err(vd, "screen depth %i not supported", i_depth);
        ReleaseDC(CommonVideoHWND(sys->video_wnd), window_dc);
        return VLC_EGENERIC;
    }

    /* Initialize offscreen bitmap */
    sys->bmiInfo.bmiHeader = (BITMAPINFOHEADER) {
        .biSize         = sizeof(BITMAPINFOHEADER),
        .biPlanes       = 1,
        .biBitCount     = i_depth,
        .biCompression  = BI_RGB,
    };

    sys->off_dc = CreateCompatibleDC(window_dc);

    video_format_t crop;
    video_format_ApplyRotation(&crop, vd->source);
    int err = VLC_EGENERIC;
    if (sys->off_dc && !ChangeSize(vd, window_dc) && !ChangePlace(vd, window_dc, &crop))
        err = VLC_SUCCESS;

    ReleaseDC(hwnd, window_dc);

    return err;
}

static void Clean(vout_display_t *vd)
{
    vout_display_sys_t *sys = vd->sys;

    if (sys->off_dc)
        DeleteDC(sys->off_dc);
    if (sys->off_bitmap)
        DeleteObject(sys->off_bitmap);
}
