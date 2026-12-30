// D3D11 shader stitching for dual-lens camera frames.
// The shader ports the projection and seam math in projection.h / stitcher.h.
#include "compat.h"

#ifdef _WIN32
#include <d3d11.h>
#include <d3dcompiler.h>
#endif

#include "gpu_stitch.h"

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#ifdef _WIN32
#include <libavutil/hwcontext_d3d11va.h>
#endif
#include <libavutil/pixfmt.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace vlc360 {

#ifdef _WIN32
namespace {

const char* kShaderSource = R"HLSL(
static const float PI = 3.14159265358979323846;
static const float TAU = 6.28318530717958647692;
static const float FEATHER = 0.0025;
static const float TILE_FEATHER = 2.5;

cbuffer SeamCB : register(b0) {
    float4 seamData[384]; // offset, tangent, bias, cut
    float4 correction[384]; // U, V, additional MAX feather, unused
};

cbuffer ParamsCB : register(b1) {
    float4 horizonRight;
    float4 horizonDown;
    float4 horizonForward;
    float4 sizes;   // x=outW, y=outH, z=srcW, w=srcH
    float4 texSize; // x=textureW, y=textureH
    float4 flags;   // x=full, y=isMax, z=leftChroma, w=seamEnabled
    float4 lensP[2][5];
    float4 lensO[2]; // sy, cy, sp, cp
    float4 lensR[2]; // sr, cr, 0, 0
};

SamplerState samp : register(s0);
Texture2D<float> texY0 : register(t0);
Texture2D<float> texY1 : register(t1);
Texture2D<float2> texUV0 : register(t2);
Texture2D<float2> texUV1 : register(t3);

struct VSOut {
    float4 pos : SV_POSITION;
};

VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    float2 p = float2(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0);
    o.pos = float4(p, 0.0, 1.0);
    return o;
}

float smooth01(float t) {
    t = saturate(t);
    return t * t * (3.0 - 2.0 * t);
}

float seamAt(int channel, float row, int base, int count, bool wrap) {
    int i = int(floor(row));
    i = clamp(i, 0, count - 1);
    int j = i + 1 < count ? i + 1 : (wrap ? 0 : i);
    float a = seamData[base + i][channel];
    float b = seamData[base + j][channel];
    return lerp(a, b, saturate(row - float(i)));
}

float seamRing(int channel, float row) {
    int i = int(floor(row)) % 384;
    if (i < 0) i += 384;
    int j = (i + 1) % 384;
    float f = row - floor(row);
    return lerp(seamData[i][channel], seamData[j][channel], f);
}

float3 seamShift(float3 ray, float delta) {
    float z = ray.z + delta;
    float scale = sqrt(max(0.0, (1.0 - z * z) / max(1e-9, 1.0 - ray.z * ray.z)));
    return float3(ray.x * scale, ray.y * scale, z);
}

float3 seamAligned(float3 ray, int track, float row) {
    float weight = (track != 0 ? -1.0 : 1.0) * (1.0 - smooth01(abs(ray.z) / 0.16));
    float angle = weight * seamRing(1, row);
    float3 r = seamShift(ray, weight * seamRing(0, row));
    float c = cos(angle), s = sin(angle);
    return float3(c * r.x - s * r.y, s * r.x + c * r.y, r.z);
}

float3 rotateLens(int track, float3 ray) {
    float4 o = lensO[track];
    float4 r = lensR[track];
    float sy = o.x, cy = o.y, sp = o.z, cp = o.w;
    float sr = r.x, cr = r.y;
    float a = cy * ray.y + sy * ray.z;
    float b = -sy * ray.y + cy * ray.z;
    float sign = track != 0 ? -1.0 : 1.0;
    float c = (-cp * ray.x - sp * b) * sign;
    float z = (-sp * ray.x + cp * b) * sign;
    return float3(cr * a - sr * c, sr * a + cr * c, z);
}

float2 projectLens(int track, float3 ray) {
    float3 d = rotateLens(track, ray);
    float p0 = lensP[track][0].x;
    float x = d.x / (d.z + p0);
    float y = d.y / (d.z + p0);
    float r2 = x * x + y * y;
    float k = 1.0 + r2 * (lensP[track][2].w + r2 * (lensP[track][3].x + r2 * lensP[track][3].y));
    float tang0 = lensP[track][3].z;
    float tang1 = lensP[track][3].w;
    float u = x * k + 2.0 * tang0 * x * y + tang1 * (r2 + 2.0 * x * x);
    float v = y * k + 2.0 * tang1 * x * y + tang0 * (r2 + 2.0 * y * y);
    const float scale = 3840.0 / 5632.0;
    float p1 = lensP[track][0].y;
    float p2 = lensP[track][0].z;
    float p3 = lensP[track][0].w;
    float p4 = lensP[track][1].x;
    return float2(1919.5 + scale * (p1 * u + p3 - 4000.0 - float(track) * 8000.0),
                  1919.5 + scale * (p2 * v + p4 - 3000.0));
}

struct FP {
    float2 first;
    float2 second;
    int firstTrack;
    int secondTrack;
    float blend;
    float luma;
    float2 chroma;
};

FP maxEac(float3 ray) {
    FP fp;
    fp.blend = 0.0;
    fp.luma = 0.0;
    fp.chroma = 0.0;
    float ax = abs(ray.x), ay = abs(ray.y), az = abs(ray.z);
    int track = 0;
    int face = 1;
    float u, v;
    if (az >= ax && az >= ay) {
        track = ray.z < 0.0 ? 1 : 0;
        u = (track != 0 ? -ray.y : ray.x) / az;
        v = (track != 0 ? -ray.x : ray.y) / az;
    } else if (ax >= ay) {
        face = ray.x > 0.0 ? 2 : 0;
        u = (face == 2 ? -ray.z : ray.z) / ax;
        v = ray.y / ax;
    } else {
        track = 1;
        face = ray.y > 0.0 ? 0 : 2;
        u = (face == 2 ? ray.z : -ray.z) / ay;
        v = -ray.x / ay;
    }
    float eacU = 0.5 + (2.0 / PI) * atan(u);
    float eacV = 0.5 + (2.0 / PI) * atan(v);
    float y = clamp(1344.0 * eacV - 0.5, 0.0, 1343.0);
    if (face == 1) {
        float x = clamp(1376.0 + clamp(1344.0 * eacU - 0.5, 0.0, 1343.0), 0.0, 4095.0);
        fp.first = float2(x, y);
        fp.second = fp.first;
        fp.firstTrack = track;
        fp.secondTrack = track;
        return fp;
    }
    float x = clamp(1312.0 * eacU - 0.5, 0.0, 1311.0);
    float start = face == 2 ? 2720.0 : 0.0;
    float d = x - 655.5;
    int tile = 2 * track + (face == 2 ? 1 : 0);
    int base = tile * 96;
    float row = y * (96.0 - 1.0) / 1343.0;
    float weight = 1.0 - smooth01(abs(d) / 128.0);
    float offset = seamAt(0, row, base, 96, false);
    float shift = offset * weight;
    float bias = seamAt(2, row, base, 96, false) * weight * 0.5;
    float arc = seamAt(1, row, base, 96, false) * weight;
    float2 left = float2(start + x + shift, clamp(y + arc, 0.0, 1343.0));
    float2 right = float2(start + x + 64.0 - shift, clamp(y - arc, 0.0, 1343.0));
    float cut = seamAt(3, row, base, 96, false);
    float distance = d - cut;
    int i = min(int(row), 95);
    float3 adjust = lerp(correction[base+i], correction[base+min(i+1,95)], row-i).xyz;
    float extra = adjust.z;
    float feather = min(TILE_FEATHER + extra, 30.5 - abs(cut) - abs(offset));
    float blend = smooth01(0.5 + distance / (2.0 * feather));
    fp.chroma = adjust.xy * weight * (0.5 - blend);
    if (distance <= -feather) {
        fp.first = left;
        fp.second = left;
        fp.firstTrack = track;
        fp.secondTrack = track;
        fp.luma = bias;
        return fp;
    }
    if (distance >= feather) {
        fp.first = right;
        fp.second = right;
        fp.firstTrack = track;
        fp.secondTrack = track;
        fp.luma = -bias;
        return fp;
    }
    fp.first = left;
    fp.second = right;
    fp.firstTrack = track;
    fp.secondTrack = track;
    fp.blend = blend;
    fp.luma = bias * (1.0 - 2.0 * blend);
    return fp;
}

FP dualLens(float3 ray) {
    FP fp;
    fp.blend = 0.0;
    fp.luma = 0.0;
    fp.chroma = 0.0;
    int track = ray.z < 0.0 ? 1 : 0;
    if (abs(ray.z) >= 0.16) {
        fp.first = projectLens(track, ray);
        fp.second = fp.first;
        fp.firstTrack = track;
        fp.secondTrack = track;
        return fp;
    }
    float turn = atan2(ray.y, ray.x) / TAU;
    if (turn < 0.0) turn += 1.0;
    float row = fmod(turn * 384.0, 384.0);
    float cut = seamRing(3, row);
    float distance = ray.z - cut;
    float blend = smooth01(0.5 - distance / (2.0 * FEATHER));
    float weight = 1.0 - smooth01(abs(ray.z) / 0.16);
    float bias = seamRing(2, row) * weight * (0.5 - blend);
    int i = int(row) % 384;
    fp.chroma = lerp(correction[i].xy, correction[(i+1)%384].xy, frac(row)) * weight * (0.5 - blend);
    if (abs(distance) >= FEATHER) {
        int side = distance < 0.0 ? 1 : 0;
        fp.first = projectLens(side, seamAligned(ray, side, row));
        fp.second = fp.first;
        fp.firstTrack = side;
        fp.secondTrack = side;
        fp.luma = bias;
        return fp;
    }
    fp.first = projectLens(0, seamAligned(ray, 0, row));
    fp.second = projectLens(1, seamAligned(ray, 1, row));
    fp.firstTrack = 0;
    fp.secondTrack = 1;
    fp.blend = blend;
    fp.luma = bias;
    return fp;
}

float sampleY(int track, float2 p) {
    float2 q = clamp(p, float2(0.0, 0.0), sizes.zw - 1.0);
    float2 uv = float2((q.x + 0.5) / texSize.x, (q.y + 0.5) / texSize.y);
    if (track == 0) return texY0.SampleLevel(samp, uv, 0).x * 255.0;
    return texY1.SampleLevel(samp, uv, 0).x * 255.0;
}

float2 sampleUV(int track, float2 p) {
    float2 q = clamp(p, float2(0.0, 0.0), sizes.zw - 1.0);
    float xoff = flags.z > 0.5 ? 1.0 : 0.5;
    float2 uv = float2((q.x + xoff) / texSize.x, (q.y + 0.5) / texSize.y);
    if (track == 0) return texUV0.SampleLevel(samp, uv, 0).xy * 255.0;
    return texUV1.SampleLevel(samp, uv, 0).xy * 255.0;
}

float3 makeRay(float2 p) {
    float angle = TAU * ((p.x + 0.5) / sizes.x - 0.5);
    float lat = PI * ((p.y + 0.5) / sizes.y - 0.5);
    float c = cos(lat), s = sin(lat);
    float3 lon = float3(sin(angle), 0.0, cos(angle));
    return horizonRight.xyz * (lon.x * c) + horizonDown.xyz * s + horizonForward.xyz * (lon.z * c);
}

FP footprint(float2 p) {
    float3 ray = makeRay(p);
    if (flags.y > 0.5) return maxEac(ray);
    return dualLens(ray);
}

float4 PSY(float4 pos : SV_POSITION) : SV_TARGET {
    float2 p = pos.xy - 0.5;
    FP map = footprint(p);
    float y = sampleY(map.firstTrack, map.first);
    if (map.blend > 0.0) {
        float y2 = sampleY(map.secondTrack, map.second);
        y = lerp(y, y2, map.blend);
    }
    y = clamp(y + map.luma, 0.0, 255.0);
    if (flags.x > 0.5) y = 16.0 + y * 219.0 / 255.0;
    return float4(saturate(y / 255.0), 0.0, 0.0, 1.0);
}

float4 PSUV(float4 pos : SV_POSITION) : SV_TARGET {
    float2 p = float2(2.0 * pos.x - 1.0, 2.0 * pos.y - 1.0);
    FP map = footprint(p);
    float2 uv = sampleUV(map.firstTrack, map.first);
    if (map.blend > 0.0) {
        float2 uv2 = sampleUV(map.secondTrack, map.second);
        uv = lerp(uv, uv2, map.blend);
    }
    uv = clamp(uv + map.chroma, 0.0, 255.0);
    if (flags.x > 0.5) uv = 128.0 + (uv - 128.0) * 224.0 / 255.0;
    uv = saturate(uv / 255.0);
    return float4(uv.x, uv.y, 0.0, 1.0);
}
)HLSL";

struct SeamCB {
    float data[384][4];
    float correction[384][4];
};
struct ParamsCB {
    float horizonRight[4];
    float horizonDown[4];
    float horizonForward[4];
    float sizes[4];
    float texSize[4];
    float flags[4];
    float lensP[2][5][4];
    float lensO[2][4];
    float lensR[2][4];
};
static_assert(sizeof(SeamCB) % 16 == 0, "SeamCB alignment");
static_assert(sizeof(ParamsCB) % 16 == 0, "ParamsCB alignment");

template <typename T>
void release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

}  // namespace

struct GpuStitcher::Impl {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* psY = nullptr;
    ID3D11PixelShader* psUV = nullptr;
    ID3D11Buffer* cbSeam = nullptr;
    ID3D11Buffer* cbParams = nullptr;
    ID3D11SamplerState* sampler = nullptr;
    ID3D11RasterizerState* rasterizer = nullptr;
    ID3D11Texture2D* rtY = nullptr;
    ID3D11Texture2D* rtUV = nullptr;
    ID3D11RenderTargetView* rtvY = nullptr;
    ID3D11RenderTargetView* rtvUV = nullptr;
    ID3D11Texture2D* stagingY = nullptr;
    ID3D11Texture2D* stagingUV = nullptr;
    int width = 0;
    int height = 0;
    bool isMax = false;
    void (*lock)(void*) = nullptr;
    void (*unlock)(void*) = nullptr;
    void* lock_ctx = nullptr;

    void destroy() {
        release(rtvY);
        release(rtvUV);
        release(rtY);
        release(rtUV);
        release(stagingY);
        release(stagingUV);
        release(cbSeam);
        release(cbParams);
        release(rasterizer);
        release(sampler);
        release(psUV);
        release(psY);
        release(vs);
        device = nullptr;
        context = nullptr;
    }
};

GpuStitcher::GpuStitcher() = default;
GpuStitcher::~GpuStitcher() {
    shutdown();
    delete impl_;
    impl_ = nullptr;
}

void GpuStitcher::shutdown() {
    if (impl_) impl_->destroy();
}

bool GpuStitcher::available() const {
    return impl_ && impl_->device && impl_->context;
}

bool GpuStitcher::init(AVBufferRef* hw_device, int width, int height, bool is_max, std::string& error) {
    shutdown();
    if (!impl_) impl_ = new Impl();
    if (!hw_device || !hw_device->data) {
        error = "no hardware device context";
        return false;
    }
    auto* dev_ctx = reinterpret_cast<AVHWDeviceContext*>(hw_device->data);
    auto* d3d = reinterpret_cast<AVD3D11VADeviceContext*>(dev_ctx->hwctx);
    if (!d3d || !d3d->device || !d3d->device_context) {
        error = "FFmpeg D3D11 device context unavailable";
        return false;
    }
    Impl* s = impl_;
    s->device = d3d->device;
    s->context = d3d->device_context;
    s->width = width;
    s->height = height;
    s->isMax = is_max;
    s->lock = d3d->lock;
    s->unlock = d3d->unlock;
    s->lock_ctx = d3d->lock_ctx;

    ID3DBlob* errors = nullptr;
    auto compile = [&](const char* entry, const char* target, ID3DBlob** out) -> bool {
        HRESULT hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), nullptr, nullptr,
                                nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                                out, &errors);
        if (FAILED(hr)) {
            if (errors) {
                error = std::string("shader compile failed: ") +
                        static_cast<const char*>(errors->GetBufferPointer());
                errors->Release();
                errors = nullptr;
            } else {
                error = "shader compile failed";
            }
            return false;
        }
        if (errors) {
            errors->Release();
            errors = nullptr;
        }
        return true;
    };

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psYBlob = nullptr;
    ID3DBlob* psUVBlob = nullptr;
    bool ok = compile("VSMain", "vs_5_0", &vsBlob) &&
              compile("PSY", "ps_5_0", &psYBlob) &&
              compile("PSUV", "ps_5_0", &psUVBlob);
    if (ok) {
        ok = SUCCEEDED(s->device->CreateVertexShader(vsBlob->GetBufferPointer(),
                                                     vsBlob->GetBufferSize(), nullptr, &s->vs)) &&
             SUCCEEDED(s->device->CreatePixelShader(psYBlob->GetBufferPointer(),
                                                    psYBlob->GetBufferSize(), nullptr, &s->psY)) &&
             SUCCEEDED(s->device->CreatePixelShader(psUVBlob->GetBufferPointer(),
                                                    psUVBlob->GetBufferSize(), nullptr, &s->psUV));
        if (!ok) error = "cannot create shader objects";
    }
    release(vsBlob);
    release(psYBlob);
    release(psUVBlob);
    if (!ok) {
        s->destroy();
        return false;
    }

    D3D11_BUFFER_DESC cbd{};
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    cbd.ByteWidth = sizeof(SeamCB);
    if (FAILED(s->device->CreateBuffer(&cbd, nullptr, &s->cbSeam))) {
        error = "cannot create seam constant buffer";
        s->destroy();
        return false;
    }
    cbd.ByteWidth = sizeof(ParamsCB);
    if (FAILED(s->device->CreateBuffer(&cbd, nullptr, &s->cbParams))) {
        error = "cannot create params constant buffer";
        s->destroy();
        return false;
    }

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(s->device->CreateSamplerState(&sd, &s->sampler))) {
        error = "cannot create sampler state";
        s->destroy();
        return false;
    }

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(s->device->CreateRasterizerState(&rd, &s->rasterizer))) {
        error = "cannot create rasterizer state";
        s->destroy();
        return false;
    }

    UINT support = 0;
    if (FAILED(s->device->CheckFormatSupport(DXGI_FORMAT_R8_UNORM, &support)) ||
        !(support & D3D11_FORMAT_SUPPORT_RENDER_TARGET)) {
        error = "R8_UNORM render targets unsupported";
        s->destroy();
        return false;
    }
    support = 0;
    if (FAILED(s->device->CheckFormatSupport(DXGI_FORMAT_R8G8_UNORM, &support)) ||
        !(support & D3D11_FORMAT_SUPPORT_RENDER_TARGET)) {
        error = "R8G8_UNORM render targets unsupported";
        s->destroy();
        return false;
    }

    auto make_texture = [&](int w, int h, DXGI_FORMAT fmt, UINT bind, UINT cpu, ID3D11Texture2D** tex) -> bool {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = UINT(w);
        desc.Height = UINT(h);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = fmt;
        desc.SampleDesc.Count = 1;
        desc.Usage = cpu ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT;
        desc.BindFlags = bind;
        desc.CPUAccessFlags = cpu;
        return SUCCEEDED(s->device->CreateTexture2D(&desc, nullptr, tex));
    };

    if (!make_texture(width, height, DXGI_FORMAT_R8_UNORM, D3D11_BIND_RENDER_TARGET, 0, &s->rtY) ||
        !make_texture(width / 2, height / 2, DXGI_FORMAT_R8G8_UNORM, D3D11_BIND_RENDER_TARGET, 0, &s->rtUV) ||
        !make_texture(width, height, DXGI_FORMAT_R8_UNORM, 0, D3D11_CPU_ACCESS_READ, &s->stagingY) ||
        !make_texture(width / 2, height / 2, DXGI_FORMAT_R8G8_UNORM, 0, D3D11_CPU_ACCESS_READ, &s->stagingUV)) {
        error = "cannot create panorama render/readback textures";
        s->destroy();
        return false;
    }
    if (FAILED(s->device->CreateRenderTargetView(s->rtY, nullptr, &s->rtvY)) ||
        FAILED(s->device->CreateRenderTargetView(s->rtUV, nullptr, &s->rtvUV))) {
        error = "cannot create panorama render target views";
        s->destroy();
        return false;
    }
    return true;
}

bool GpuStitcher::stitch(const AVFrame* first, const AVFrame* second, const Recording& rec,
                         const Seam& seam, Ray gravity, bool full, uint8_t* dst, std::string& error) {
    if (!available()) {
        error = "GPU stitcher not initialized";
        return false;
    }
    if (!first || !second || first->format != AV_PIX_FMT_D3D11 ||
        second->format != AV_PIX_FMT_D3D11) {
        error = "frames are not D3D11 hardware surfaces";
        return false;
    }
    Impl* s = impl_;
    struct LockGuard {
        void (*lock)(void*);
        void (*unlock)(void*);
        void* ctx;
        LockGuard(void (*l)(void*), void (*u)(void*), void* c) : lock(l), unlock(u), ctx(c) {
            if (lock) lock(ctx);
        }
        ~LockGuard() { if (unlock) unlock(ctx); }
    } guard(s->lock, s->unlock, s->lock_ctx);

    ID3D11Texture2D* tex[2] = {
        reinterpret_cast<ID3D11Texture2D*>(first->data[0]),
        reinterpret_cast<ID3D11Texture2D*>(second->data[0])
    };
    D3D11_TEXTURE2D_DESC texDesc{};
    if (tex[0]) tex[0]->GetDesc(&texDesc);
    const UINT slice[2] = {
        static_cast<UINT>(reinterpret_cast<intptr_t>(first->data[1])),
        static_cast<UINT>(reinterpret_cast<intptr_t>(second->data[1]))
    };
    if (!tex[0] || !tex[1]) {
        error = "missing D3D11 texture in hardware frame";
        return false;
    }

    ID3D11ShaderResourceView* srvY[2] = {nullptr, nullptr};
    ID3D11ShaderResourceView* srvUV[2] = {nullptr, nullptr};
    auto make_srv = [&](ID3D11Texture2D* texture, UINT arraySlice, DXGI_FORMAT fmt,
                        ID3D11ShaderResourceView** out) -> bool {
        D3D11_TEXTURE2D_DESC td{};
        texture->GetDesc(&td);
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format = fmt;
        if (td.ArraySize == 1) {
            desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            desc.Texture2D.MostDetailedMip = 0;
            desc.Texture2D.MipLevels = 1;
        } else {
            desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            desc.Texture2DArray.MostDetailedMip = 0;
            desc.Texture2DArray.MipLevels = 1;
            desc.Texture2DArray.FirstArraySlice = arraySlice;
            desc.Texture2DArray.ArraySize = 1;
        }
        return SUCCEEDED(s->device->CreateShaderResourceView(texture, &desc, out));
    };
    bool ok = make_srv(tex[0], slice[0], DXGI_FORMAT_R8_UNORM, &srvY[0]) &&
              make_srv(tex[1], slice[1], DXGI_FORMAT_R8_UNORM, &srvY[1]) &&
              make_srv(tex[0], slice[0], DXGI_FORMAT_R8G8_UNORM, &srvUV[0]) &&
              make_srv(tex[1], slice[1], DXGI_FORMAT_R8G8_UNORM, &srvUV[1]);
    if (!ok) {
        for (auto*& v : srvY) release(v);
        for (auto*& v : srvUV) release(v);
        error = "cannot create shader resource views for hardware frames";
        return false;
    }

    SeamCB seamCb{};
    for (int i = 0; i < Seam::rows; ++i) {
        seamCb.data[i][0] = seam.offset[i];
        seamCb.data[i][1] = seam.tangent[i];
        seamCb.data[i][2] = seam.bias[i];
        seamCb.data[i][3] = seam.cut[i];
        seamCb.correction[i][0] = seam.u[i];
        seamCb.correction[i][1] = seam.v[i];
        seamCb.correction[i][2] = seam.extra_feather[i];
    }
    ParamsCB params{};
    const Horizon h(gravity);
    params.horizonRight[0] = float(h.right.x);
    params.horizonRight[1] = float(h.right.y);
    params.horizonRight[2] = float(h.right.z);
    params.horizonDown[0] = float(h.down.x);
    params.horizonDown[1] = float(h.down.y);
    params.horizonDown[2] = float(h.down.z);
    params.horizonForward[0] = float(h.forward.x);
    params.horizonForward[1] = float(h.forward.y);
    params.horizonForward[2] = float(h.forward.z);
    params.sizes[0] = float(s->width);
    params.sizes[1] = float(s->height);
    params.sizes[2] = float(first->width);
    params.sizes[3] = float(first->height);
    params.texSize[0] = float(texDesc.Width);
    params.texSize[1] = float(texDesc.Height);
    params.flags[0] = full ? 1.0f : 0.0f;
    params.flags[1] = rec.max ? 1.0f : 0.0f;
    params.flags[2] = 1.0f; // left chroma siting, matching camera recordings
    params.flags[3] = 1.0f;
    for (int i = 0; i < 2; ++i) {
        const Lens& l = rec.lenses[i];
        for (int j = 0; j < 19; ++j) {
            params.lensP[i][j / 4][j % 4] = float(l.p[j]);
        }
        params.lensO[i][0] = float(l.sy);
        params.lensO[i][1] = float(l.cy);
        params.lensO[i][2] = float(l.sp);
        params.lensO[i][3] = float(l.cp);
        params.lensR[i][0] = float(l.sr);
        params.lensR[i][1] = float(l.cr);
    }

    auto upload = [&](ID3D11Buffer* buffer, const void* data, size_t size) -> bool {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(s->context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
        std::memcpy(mapped.pData, data, size);
        s->context->Unmap(buffer, 0);
        return true;
    };
    if (!upload(s->cbSeam, &seamCb, sizeof(seamCb)) ||
        !upload(s->cbParams, &params, sizeof(params))) {
        for (auto*& v : srvY) release(v);
        for (auto*& v : srvUV) release(v);
        error = "cannot upload stitch constants";
        return false;
    }

    ID3D11ShaderResourceView* views[4] = {srvY[0], srvY[1], srvUV[0], srvUV[1]};
    s->context->IASetInputLayout(nullptr);
    s->context->RSSetState(s->rasterizer);
    s->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s->context->VSSetShader(s->vs, nullptr, 0);
    s->context->PSSetSamplers(0, 1, &s->sampler);
    s->context->PSSetConstantBuffers(0, 1, &s->cbSeam);
    s->context->PSSetConstantBuffers(1, 1, &s->cbParams);
    s->context->PSSetShaderResources(0, 4, views);

    auto draw_pass = [&](ID3D11RenderTargetView* rtv, int w, int h, ID3D11PixelShader* ps) {
        D3D11_VIEWPORT vp{};
        vp.Width = float(w);
        vp.Height = float(h);
        vp.MaxDepth = 1.0f;
        s->context->RSSetViewports(1, &vp);
        s->context->OMSetRenderTargets(1, &rtv, nullptr);
        s->context->PSSetShader(ps, nullptr, 0);
        s->context->Draw(3, 0);
    };
    draw_pass(s->rtvY, s->width, s->height, s->psY);
    s->context->CopyResource(s->stagingY, s->rtY);
    draw_pass(s->rtvUV, s->width / 2, s->height / 2, s->psUV);
    s->context->CopyResource(s->stagingUV, s->rtUV);

    D3D11_MAPPED_SUBRESOURCE mapY{}, mapUV{};
    if (FAILED(s->context->Map(s->stagingY, 0, D3D11_MAP_READ, 0, &mapY)) ||
        FAILED(s->context->Map(s->stagingUV, 0, D3D11_MAP_READ, 0, &mapUV))) {
        if (mapY.pData) s->context->Unmap(s->stagingY, 0);
        if (mapUV.pData) s->context->Unmap(s->stagingUV, 0);
        for (auto*& v : srvY) release(v);
        for (auto*& v : srvUV) release(v);
        error = "cannot map panorama readback textures";
        return false;
    }
    for (int y = 0; y < s->height; ++y) {
        std::memcpy(dst + std::size_t(y) * s->width,
                    static_cast<const uint8_t*>(mapY.pData) + std::size_t(y) * mapY.RowPitch,
                    std::size_t(s->width));
    }
    for (int y = 0; y < s->height / 2; ++y) {
        std::memcpy(dst + std::size_t(s->width) * s->height + std::size_t(y) * s->width,
                    static_cast<const uint8_t*>(mapUV.pData) + std::size_t(y) * mapUV.RowPitch,
                    std::size_t(s->width));
    }
    s->context->Unmap(s->stagingY, 0);
    s->context->Unmap(s->stagingUV, 0);
    for (auto*& v : srvY) release(v);
    for (auto*& v : srvUV) release(v);
    return true;
}

#else

struct GpuStitcher::Impl {};

GpuStitcher::GpuStitcher() = default;
GpuStitcher::~GpuStitcher() = default;
void GpuStitcher::shutdown() {}
bool GpuStitcher::available() const { return false; }
bool GpuStitcher::init(AVBufferRef*, int, int, bool, std::string& error) {
    error = "GPU stitching requires Windows D3D11";
    return false;
}
bool GpuStitcher::stitch(const AVFrame*, const AVFrame*, const Recording&, const Seam&, Ray,
                         bool, uint8_t*, std::string& error) {
    error = "GPU stitching requires Windows D3D11";
    return false;
}

#endif

}  // namespace vlc360
