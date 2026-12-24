#!/usr/bin/env python3
"""Run production resource transactions with ordinary failing D3D calls."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

REPO = Path(__file__).resolve().parents[2]
D3D = REPO / "modules/video_output/win32"
CORE = REPO / "src/video_output"


def function(file_name, declaration, directory=D3D):
    source = (directory / file_name).read_text()
    start = source.index(declaration)
    opening = source.index("{", start)
    depth = 1
    end = opening
    while depth:
        end += 1
        depth += (source[end] == "{") - (source[end] == "}")
    return source[start:end + 1]


def run(name, definitions, body, main):
    with tempfile.TemporaryDirectory() as scratch:
        cpp = Path(scratch) / f"{name}.cpp"
        cpp.write_text(f"{definitions}\n{body}\n{main}")
        binary = cpp.with_suffix("")
        subprocess.run(shlex.split(os.environ.get("CXX", "c++"))
                       + ["-std=c++17", str(cpp), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


STAGING = r"""
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <utility>

#define DXGI_MAX_SHADER_VIEW 2
#define PICTURE_PLANE_MAX 2
#define VLC_SUCCESS 0
#define VLC_EGENERIC -1
#define FAILED(hr) ((hr) < 0)
#define msg_Err(...) ((void)0)
#define msg_Dbg(...) ((void)0)
#define D3D11_VPOV_DIMENSION_TEXTURE2D 1
using HRESULT = int;

struct Object {
    unsigned refs = 1;
    void Release() { assert(refs > 0); --refs; }
};
using ID3D11Texture2D = Object;
using ID3D11VideoProcessorOutputView = Object;
template <typename T> struct ComPtr {
    T *value = nullptr;
    ~ComPtr() { Reset(); }
    T *Get() const { return value; }
    void Reset() { if (value) value->Release(); value = nullptr; }
    T **ReleaseAndGetAddressOf() { Reset(); return &value; }
    ComPtr &operator=(ComPtr &&other) {
        Reset(); value = std::exchange(other.value, nullptr); return *this;
    }
};
struct D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC {
    int ViewDimension;
    struct { int MipSlice; } Texture2D;
};
struct picture_sys_d3d11_t {
    Object *texture[2];
    Object *renderSrc[2];
};
void ReleaseD3D11PictureSys(picture_sys_d3d11_t *pic) {
    for (auto *p : pic->renderSrc) if (p) p->Release();
    for (auto *p : pic->texture) if (p) p->Release();
}
struct video_format_t { unsigned i_width, i_height, i_chroma; };
struct plane_t { unsigned value; };
struct Format { unsigned fourcc; };
unsigned fail;
Object *candidateTexture, *candidateShader, *candidateOutput;

struct VideoDevice {
    int CreateVideoProcessorOutputView(Object *, Object *,
            D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC *, Object **out) {
        if (fail == 3) return -1;
        *out = candidateOutput;
        return 0;
    }
};
struct d3d11_device_t { void *d3ddevice; };
struct vout_display_sys_t {
    bool use_staging_texture = true;
    picture_sys_d3d11_t stagingSys = {};
    plane_t stagingPlanes[2] = {};
    d3d11_device_t *d3d_dev = nullptr;
    struct { struct { unsigned i_width, i_height; Format *textureFormat; } generic; } picQuad;
    struct {
        bool processor = true;
        VideoDevice *d3dviddev = nullptr;
        ComPtr<Object> enumerator, outputView;
    } old_feature;
};
struct vout_display_t { void *sys; video_format_t *source; };
bool is_d3d11_opaque(unsigned) { return false; }
void *vlc_object_logger(vout_display_t *) { return nullptr; }

int AllocateTextures(vout_display_t *, d3d11_device_t *, Format *,
                     video_format_t *, bool, Object **textures, plane_t *planes) {
    if (fail == 1) return -1;
    textures[0] = candidateTexture;
    planes[0].value = 2;
    return 0;
}
int D3D11_AllocateResourceView(void *, void *, Format *, Object **, unsigned,
                               Object **views) {
    if (fail == 2) return -1;
    views[0] = candidateShader;
    return 0;
}
"""

STAGING_TEST = r"""
int main() {
    Object previousTexture, previousShader, previousOutput;
    d3d11_device_t device{};
    VideoDevice videoDevice;
    Format fmt{};
    vout_display_sys_t sys;
    sys.d3d_dev = &device;
    sys.picQuad.generic.textureFormat = &fmt;
    sys.picQuad.generic.i_width = sys.picQuad.generic.i_height = 8;
    sys.old_feature.d3dviddev = &videoDevice;
    *sys.old_feature.outputView.ReleaseAndGetAddressOf() = &previousOutput;
    sys.stagingSys.texture[0] = &previousTexture;
    sys.stagingSys.renderSrc[0] = &previousShader;
    sys.stagingPlanes[0].value = 1;
    video_format_t source{};
    vout_display_t display{&sys, &source};

    for (fail = 1; fail <= 3; ++fail) {
        Object texture, shader, view;
        candidateTexture = &texture;
        candidateShader = &shader;
        candidateOutput = &view;
        assert(UpdateStaging(&display, &source) == VLC_EGENERIC);
        assert(previousTexture.refs == 1 && previousShader.refs == 1 && previousOutput.refs == 1);
        assert(sys.stagingSys.texture[0] == &previousTexture && sys.stagingPlanes[0].value == 1);
        assert(texture.refs == (fail == 1));
        assert(shader.refs == (fail <= 2));
    }

    Object texture, shader, view;
    candidateTexture = &texture;
    candidateShader = &shader;
    candidateOutput = &view;
    fail = 0;
    assert(UpdateStaging(&display, &source) == VLC_SUCCESS);
    assert(!previousTexture.refs && !previousShader.refs && !previousOutput.refs);
    assert(sys.stagingSys.texture[0] == &texture && sys.old_feature.outputView.Get() == &view);
    assert(sys.stagingPlanes[0].value == 2);

    sys.use_staging_texture = false;
    assert(UpdateStaging(&display, &source) == VLC_SUCCESS);
    assert(!texture.refs && !shader.refs && !view.refs);
    assert(!sys.stagingSys.texture[0] && !sys.old_feature.outputView.Get());
}
"""

SHADERS = r"""
#include <cassert>
#include <cstddef>
#include <initializer_list>
#define DXGI_MAX_RENDER_TARGET 2
#define D3D11_FILTER_MIN_MAG_MIP_POINT 1
#define D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT 2
#define D3D11_TEXTURE_ADDRESS_CLAMP 3
#define D3D11_COMPARISON_ALWAYS 4
#define D3D11_FLOAT32_MAX 1e12f
#define FAILED(hr) ((hr) < 0)
#define msg_Err(...) ((void)0)
struct vlc_object_t {};
using HRESULT = int;
struct D3D11_SAMPLER_DESC {
    int Filter, AddressU, AddressV, AddressW, ComparisonFunc;
    float MinLOD, MaxLOD;
};
struct Slot {
    int *value = nullptr;
    void Reset() { value = nullptr; }
    int **operator&() { return &value; }
};
struct Device {
    unsigned calls = 0, failAt = 0;
    int object;
    HRESULT create(int **slot) {
        if (++calls == failAt) return -7;
        *slot = &object;
        return 0;
    }
    HRESULT CreateSamplerState(D3D11_SAMPLER_DESC *, int **slot) { return create(slot); }
    HRESULT CreatePixelShader(void *buffer, size_t len, void *, int **slot) {
        assert(buffer && len > 0);
        return create(slot);
    }
};
struct d3d11_device_t { Device *d3ddevice; };
struct d3d11_quad_t { Slot SamplerStates[2], d3dpixelShader[2]; };
struct d3d_shader_blob {
    void *opaque;
    void (*pf_release)(d3d_shader_blob *);
    size_t buf_size;
    void *buffer;
};
"""

SHADERS_TEST = r"""
void release_blob(d3d_shader_blob *blob)
{
    ++*static_cast<unsigned *>(blob->opaque);
}

int main() {
    for (unsigned n : {1u, 2u}) {
        for (unsigned failure = 0; failure <= 2 + n; ++failure) {
            Device driver;
            driver.failAt = failure;
            d3d11_device_t device{&driver};
            d3d11_quad_t quad;
            unsigned first = 0, second = 0;
            d3d_shader_blob blobs[2] = {{&first, release_blob, sizeof(first), &first}, {}};
            if (n == 2)
                blobs[1] = {&second, release_blob, sizeof(second), &second};

            assert(D3D11_SetQuadPixelShader(nullptr, &device, false, &quad, blobs)
                   == (failure ? -7 : 0));
            assert(first == 1 && second == n - 1);
            assert(blobs[0].opaque == nullptr && blobs[1].opaque == nullptr);
            assert(driver.calls == (failure ? failure : 2 + n));
        }
    }
}
"""

RESIZE = r"""
#include <cassert>
#include <cstddef>
#define VLC_SUCCESS 0
#define VLC_EGENERIC -1
#define VLC_OBJECT(x) (x)
#define WINAPI_FAMILY_PARTITION(x) 0
#define msg_Err(...) ((void)0)
#define container_of(ptr, type, member) (reinterpret_cast<type *>(ptr))
enum { upscale_None, upscale_VideoProcessor, upscale_SuperResolution };
struct video_format_t {
    unsigned i_width, i_height, i_x_offset, i_y_offset, i_visible_width,
             i_visible_height, i_sar_num, i_sar_den;
    int orientation;
};
struct vout_display_place_t { int x, y; unsigned width, height; };
struct vout_display_t;
struct Quad {
    video_format_t quad_fmt;
    struct { unsigned i_width, i_height; } generic;
    void UpdateViewport(const vout_display_place_t *, void *) {}
};
struct vlc_display_operations { int (*reset_pictures)(vout_display_t *, video_format_t *); };
struct vout_display_cfg_t { struct { unsigned width, height; } display; int viewpoint; };
struct vout_display_sys_t {
    int upscaleMode;
    void *scaleProc, *d3d_dev;
    Quad picQuad;
    struct { void *pixelFormat; int orientation; } display;
    vout_display_place_t scalePlace;
    bool place_changed;
};
struct vout_display_t {
    const vlc_display_operations *ops;
    void *sys;
    const video_format_t *source;
    const video_format_t *fmt;
    const vout_display_place_t *place;
    const vout_display_cfg_t *cfg;
};
struct vout_display_priv_t { vout_display_t display; int *converter; video_format_t display_fmt; };
void VoutConverterRelease(int *converter) { ++*converter; }
int VoutConverterCreate(vout_display_t *) { return VLC_SUCCESS; }
template <typename... T> void D3D11_UpscalerUpdate(T...) {}
bool D3D11_UpscalerUsed(void *) { return false; }
void D3D11_UpscalerGetSize(void *, unsigned *, unsigned *) {}
bool vout_display_PlaceEquals(const vout_display_place_t *, const vout_display_place_t *)
{ return true; }
#define msg_Dbg(...) ((void)0)
void d3d11_device_lock(void *) {}
void d3d11_device_unlock(void *) {}
template <typename... T> void D3D11_UpdateQuadPosition(T...) {}
template <typename... T> void D3D11_UpdateViewpoint(T...) {}
int video_format_GetTransform(int, int) { return 0; }
unsigned sizes;
bool lost; // the device was removed or reset: its swapchain cannot be resized
int UpdateDisplayFormat(vout_display_t *, const video_format_t *)
{ ++sizes; return lost ? VLC_EGENERIC : VLC_SUCCESS; }
"""

RESIZE_TEST = r"""
int main() {
    // The core answers an error with reset_pictures, which this output does
    // not have. A resize that fails must neither ask for it nor be forgotten.
    vout_display_sys_t sys{};
    video_format_t source{};
    vout_display_place_t place{};
    vout_display_cfg_t cfg{};
    vlc_display_operations ops{};
    int converter = 0;
    vout_display_priv_t priv{{&ops, &sys, &source, &source, &place, &cfg}, &converter, {}};
    lost = true;
    sys.place_changed = true;
    assert(SetDisplaySize(&priv.display, 640, 480) == VLC_SUCCESS);
    assert(sizes == 1 && sys.place_changed);
    sys.place_changed = false;
    assert(UpdateSource(&priv.display, true) == VLC_SUCCESS);
    assert(sizes == 2 && sys.place_changed);

    vout_display_Reset(&priv.display);
    assert(priv.converter == &converter && converter == 0);

    lost = false;
    assert(SetDisplaySize(&priv.display, 640, 480) == VLC_SUCCESS);
    assert(sizes == 3 && !sys.place_changed);
}
"""

if __name__ == "__main__":
    run("resize", RESIZE,
        function("direct3d11.cpp", "static int UpdateSize(vout_display_t *vd)")
        + "\n" + function("direct3d11.cpp", "static int SetDisplaySize(vout_display_t *vd,")
        + "\n" + function("direct3d11.cpp", "static int UpdateSource(vout_display_t *vd,")
        + "\n" + function("display.c", "static void vout_display_Reset(", CORE),
        RESIZE_TEST)
    run("staging", STAGING, function("direct3d11.cpp", "static int UpdateStaging("), STAGING_TEST)
    run("shaders", SHADERS,
        function("d3d_shaders.h", "static inline void D3D_ShaderBlobRelease(")
        + "\n" + function("d3d11_shaders.cpp", "HRESULT D3D11_SetQuadPixelShader("),
        SHADERS_TEST)
