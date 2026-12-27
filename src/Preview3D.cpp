#include "Preview3D.h"

#include <d3dcompiler.h>
#include <imgui_impl_dx11.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace tessera::studio {

namespace {

char const kShader[] = R"(
cbuffer C : register(b0) { row_major float4x4 mvp; float4 light; float4 eye; float4 lcol; float4 amb; float4 pp[4]; float4 pc[4]; };
struct VI { float3 p : POSITION; float2 uv : TEXCOORD0; float4 c : COLOR; float4 n : NORMAL; float3 tu : TANGENT; float3 tv : BINORMAL; };
struct VO { float4 p : SV_POSITION; float2 uv : TEXCOORD0; float4 c : COLOR; float4 n : NORMAL; float3 tu : TANGENT; float3 tv : BINORMAL; float3 w : TEXCOORD1; };
VO vs(VI i) { VO o; o.p = mul(float4(i.p, 1), mvp); o.uv = i.uv; o.c = i.c; o.n = i.n; o.tu = i.tu; o.tv = i.tv; o.w = i.p; return o; }
Texture2D t : register(t0);
Texture2D tn : register(t1); // labPBR normal: RG the normal (green up), B ambient occlusion
Texture2D ts : register(t2); // labPBR specular: R smoothness, G reflectance (230+ metal), A emission (255 none)
SamplerState s : register(s0);
float4 ps(VO i) : SV_TARGET {
    float4 c = t.Sample(s, i.uv) * i.c;
    clip(c.a - 0.1);
    if (eye.w < 0.5 || dot(i.n.xyz, i.n.xyz) < 0.01) return float4(c.rgb * i.n.w, c.a);
    float4 nm = tn.Sample(s, i.uv), sp = ts.Sample(s, i.uv);
    float3 V  = normalize(eye.xyz - i.w);
    float3 Nf = normalize(i.n.xyz);
    float  side = dot(Nf, V) < 0 ? -1 : 1; // both sides of a face are seen
    Nf *= side;
    float3 T = i.tu - Nf * dot(i.tu, Nf);
    T = dot(T, T) > 1e-8 ? normalize(T) : float3(1, 0, 0);
    float3 B = i.tv - Nf * dot(i.tv, Nf) - T * dot(i.tv, T);
    B = dot(B, B) > 1e-8 ? normalize(B) : cross(Nf, T);
    float2 xy = nm.rg * 2 - 1;
    float3 N  = normalize(T * xy.x - B * xy.y + Nf * sqrt(saturate(1 - dot(xy, xy))));
    float  ao = nm.b;
    float  smooth = sp.r;
    smooth = lerp(smooth, max(smooth, 0.85), lcol.w * saturate(Nf.y * 2)); // rain: surfaces facing up turn wet and glossy
    float  rough = max((1 - smooth) * (1 - smooth), 0.04);
    float  f0v = sp.g * 255;
    float  metal = f0v >= 229.5 ? 1 : 0;
    float  em = sp.a * 255 < 254.5 ? sp.a * 255 / 254 : 0;
    float3 albedo = c.rgb;
    float3 F0 = metal > 0.5 ? albedo : float3(1, 1, 1) * max(f0v / 255, 0.02);
    float  NdotV = saturate(dot(N, V)) + 1e-4;
    float  a2 = rough * rough * rough * rough;
    float  k  = (rough + 1) * (rough + 1) / 8;
    // One light: what reaches the eye from direction L with colour lc.
    float3 col = 0;
    [unroll] for (int li = 0; li < 5; ++li) {
        float3 L; float3 lc;
        if (li == 0) { L = normalize(light.xyz); lc = lcol.rgb * light.w; }
        else {
            if (li > (int)amb.w) break;
            float3 toL = pp[li - 1].xyz - i.w;
            float  dist = length(toL);
            float  att  = saturate(1 - dist / pp[li - 1].w);
            L  = toL / max(dist, 1e-4);
            lc = pc[li - 1].rgb * pc[li - 1].w * att * att;
        }
        float3 H = normalize(L + V);
        float  NdotL = saturate(dot(N, L)), NdotH = saturate(dot(N, H));
        float  d = NdotH * NdotH * (a2 - 1) + 1;
        float  D = a2 / (3.14159 * d * d);
        float3 F = F0 + (1 - F0) * pow(1 - saturate(dot(H, V)), 5);
        float  G = NdotL / (NdotL * (1 - k) + k) * NdotV / (NdotV * (1 - k) + k);
        float3 spec = D * F * G / (4 * max(NdotL, 1e-3) * NdotV);
        col += (albedo * (1 - metal) * (1 - F) + spec * 3.14159 * 0.25) * NdotL * lc;
    }
    float3 R   = reflect(-V, N); // the sky to reflect: its colour above, a dim ground below
    float3 env = lerp(amb.rgb * 0.3, amb.rgb * 1.3, saturate(R.y * 0.5 + 0.5));
    float3 Fe  = F0 + (1 - F0) * pow(1 - saturate(dot(N, V)), 5) * (1 - rough);
    float3 sky = albedo * amb.rgb * (0.5 + 0.18 * N.y) * ao * (1 - metal) + Fe * env * ao * (1 - rough * 0.7) * (metal > 0.5 ? 0.9 : 0.35);
    return float4(col + sky + albedo * em * 1.2, c.a);
}
)";

ID3D11SamplerState* gPointSampler = nullptr;

void usePointSampler(ImDrawList const*, ImDrawCmd const*) {
    auto* rs = static_cast<ImGui_ImplDX11_RenderState*>(ImGui::GetPlatformIO().Renderer_RenderState);
    if (rs && gPointSampler) rs->DeviceContext->PSSetSamplers(0, 1, &gPointSampler);
}

template <class T>
void release(T*& p) {
    if (p) p->Release(), p = nullptr;
}

struct Mat {
    float m[4][4]{};
};
Mat mul(Mat const& a, Mat const& b) {
    Mat r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k) r.m[i][j] += a.m[i][k] * b.m[k][j];
    return r;
}

ID3D11ShaderResourceView* upload(ID3D11Device* device, int w, int h, uint32_t const* pixels) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width = UINT(w), d.Height = UINT(h), d.MipLevels = 1, d.ArraySize = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage            = D3D11_USAGE_IMMUTABLE;
    d.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{pixels, UINT(w) * 4, 0};
    ID3D11Texture2D*       tex{};
    if (FAILED(device->CreateTexture2D(&d, &data, &tex))) return nullptr;
    ID3D11ShaderResourceView* srv{};
    device->CreateShaderResourceView(tex, nullptr, &srv);
    tex->Release();
    return srv;
}

// Animated textures are tall strips of square frames: show the first frame.
float frameScale(java::Image const* img) {
    if (img && img->height > img->width && img->width > 0 && img->height % img->width == 0) return float(img->width) / float(img->height);
    return 1.f;
}

// Block space (0..1, Minecraft's right-handed axes) -> view space (centred, left-handed: x mirrored
// so east stays on the right seen from the south).
std::array<float, 3> place(Quad const& q, int k) {
    return {0.5f - q.p[size_t(k * 3)], q.p[size_t(k * 3 + 1)] - 0.5f, q.p[size_t(k * 3 + 2)] - 0.5f};
}

} // namespace

bool Preview3D::init(ID3D11Device* device, ID3D11DeviceContext* context) {
    mDevice  = device;
    mContext = context;
    ID3DBlob *vsb{}, *psb{}, *err{};
    if (FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "preview", nullptr, nullptr, "vs", "vs_4_0", 0, 0, &vsb, &err))) {
        release(err);
        return false;
    }
    if (FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "preview", nullptr, nullptr, "ps", "ps_4_0", 0, 0, &psb, &err))) {
        release(err), release(vsb);
        return false;
    }
    device->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &mVs);
    device->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &mPs);
    D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 52, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BINORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 64, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    device->CreateInputLayout(layout, 6, vsb->GetBufferPointer(), vsb->GetBufferSize(), &mLayout);
    release(vsb), release(psb);

    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth      = 256;
    cb.Usage          = D3D11_USAGE_DYNAMIC;
    cb.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    device->CreateBuffer(&cb, nullptr, &mConstants);

    D3D11_SAMPLER_DESC sd{};
    sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD                               = D3D11_FLOAT32_MAX;
    device->CreateSamplerState(&sd, &mSampler);
    gPointSampler = mSampler;

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode        = D3D11_FILL_SOLID;
    rd.CullMode        = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    device->CreateRasterizerState(&rd, &mRaster);

    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable    = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
    device->CreateDepthStencilState(&dd, &mDepthState);
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    device->CreateDepthStencilState(&dd, &mDepthNoWrite);
    dd.DepthEnable    = FALSE;
    device->CreateDepthStencilState(&dd, &mNoDepth);

    D3D11_BLEND_DESC bd{};
    auto&            rt      = bd.RenderTarget[0];
    rt.BlendEnable           = TRUE;
    rt.SrcBlend              = D3D11_BLEND_SRC_ALPHA;
    rt.DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp               = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha         = D3D11_BLEND_ONE;
    rt.DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device->CreateBlendState(&bd, &mBlend);

    uint32_t const white      = 0xFFFFFFFF;
    mWhite                    = upload(device, 1, 1, &white);
    uint32_t const missing[4] = {0xFFF800F8, 0xFF000000, 0xFF000000, 0xFFF800F8}; // magenta/black checks
    mMissing                  = upload(device, 2, 2, missing);
    uint32_t const flat       = 0xFFFF8080; // labPBR: a flat normal, no occlusion
    mFlatNormal               = upload(device, 1, 1, &flat);
    uint32_t const plain      = 0xFF000A00; // labPBR: rough, a dielectric's reflectance, no light of its own
    mPlainSpecular            = upload(device, 1, 1, &plain);
    return mVs && mPs && mLayout && mConstants && mWhite && mMissing;
}

void Preview3D::pixelArt(ImDrawList* dl, bool on) {
    if (on) dl->AddCallback(usePointSampler, nullptr);
    else dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

void Preview3D::shutdown() {
    gPointSampler = nullptr;
    clearTextures();
    releaseTarget();
    release(mVs), release(mPs), release(mLayout), release(mConstants), release(mVertices);
    release(mSampler), release(mRaster), release(mDepthState), release(mNoDepth), release(mDepthNoWrite), release(mBlend), release(mWhite), release(mMissing);
    release(mFlatNormal), release(mPlainSpecular);
}

void Preview3D::clearTextures() {
    for (auto& [img, srv] : mTextures) release(srv);
    mTextures.clear();
    mTranslucent.clear();
    mQuads.clear();
    mBatches.clear();
    mHighlight = -1;
    mDirty     = true;
}

ID3D11ShaderResourceView* Preview3D::srvFor(java::Image const* image) {
    if (!image || image->empty()) return mMissing;
    auto [it, fresh] = mTextures.try_emplace(image, nullptr);
    if (fresh) it->second = upload(mDevice, image->width, image->height, image->pixels.data());
    return it->second ? it->second : mMissing;
}

ImTextureID Preview3D::texture(java::Image const* image) { return ImTextureID(srvFor(image)); }

void Preview3D::forget(java::Image const* image) {
    auto it = mTextures.find(image);
    if (it == mTextures.end()) return;
    if (it->second) it->second->Release();
    mTextures.erase(it);
}

void Preview3D::setQuads(std::vector<Quad> const& quads) {
    mQuads     = quads;
    mHighlight = -1;
    mDirty     = true;
}

void Preview3D::setBox(bool on, std::array<float, 3> min, std::array<float, 3> max) {
    if (on == mBoxOn && min == mBoxMin && max == mBoxMax) return;
    mBoxOn = on, mBoxMin = min, mBoxMax = max;
    mDirty = true;
}

void Preview3D::setMaps(std::map<java::Image const*, std::pair<java::Image const*, java::Image const*>> maps) {
    if (maps == mMaps) return;
    mMaps  = std::move(maps);
    mDirty = true;
}

void Preview3D::setLighting(Lighting const& l) {
    mLit   = l.on;
    mLight = {l.dir[0], l.dir[1], l.dir[2], l.strength};
    mLighting = l;
}

bool Preview3D::ray(float x, float y, std::array<float, 3>& origin, std::array<float, 3>& dir) const {
    if (mWidth <= 0 || mHeight <= 0) return false;
    float const nx = 2.f * x / float(mWidth) - 1.f, ny = 1.f - 2.f * y / float(mHeight);
    for (int i = 0; i < 3; ++i) origin[size_t(i)] = mEye[i], dir[size_t(i)] = mRight[i] * nx * mAspect / mYs + mUp[i] * ny / mYs + mFwd[i];
    float const l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    for (float& v : dir) v /= l;
    return true;
}

bool Preview3D::projectView(std::array<float, 3> const& p, ImVec2& out) const {
    float const q[4] = {p[0], p[1], p[2], 1};
    float       c[4]{};
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) c[j] += q[i] * mMvp.m[i][j];
    if (c[3] <= 1e-4f) return false;
    out = {(c[0] / c[3] * 0.5f + 0.5f) * float(mWidth), (0.5f - c[1] / c[3] * 0.5f) * float(mHeight)};
    return true;
}

void Preview3D::setHighlight(int quad) {
    if (quad == mHighlight) return;
    mHighlight = quad;
    mDirty     = true;
}

void Preview3D::setOptions(Options const& o) {
    bool const lines = o.grid != mOptions.grid || o.outline != mOptions.outline || o.axes != mOptions.axes || o.floor != mOptions.floor;
    mOptions         = o;
    if (lines) mDirty = true;
}

void Preview3D::orbit(float dx, float dy) {
    float const k = 0.01f * mOptions.sensitivity;
    mYaw -= dx * k * (mOptions.invertX ? -1.f : 1.f);
    mPitch = std::clamp(mPitch + dy * k * (mOptions.invertY ? -1.f : 1.f), -1.55f, 1.55f);
}
void Preview3D::pan(float dx, float dy) {
    float const k = mDist * 0.0016f;
    for (int i = 0; i < 3; ++i) mTarget[i] += -mRight[i] * dx * k + mUp[i] * dy * k;
    for (float& t : mTarget) t = std::clamp(t, -4.f, 4.f);
}

void Preview3D::flush() {
    if (mRefresh.empty()) return;
    for (auto const* img : mRefresh)
        if (auto it = mTextures.find(img); it != mTextures.end()) {
            release(it->second);
            mTextures.erase(it);
        }
    for (auto const* img : mRefresh) mTranslucent.erase(img);
    mRefresh.clear();
    mDirty = true; // the batches hold the old views
}

void Preview3D::zoom(float wheel) { mDist = std::clamp(mDist * std::pow(0.88f, wheel), 1.2f, 24.f); }

void Preview3D::setCamera(Camera const& c) {
    mYaw = c.yaw, mPitch = c.pitch, mDist = c.dist;
    for (int i = 0; i < 3; ++i) mTarget[i] = c.target[i];
}

void Preview3D::frame(std::array<float, 3> min, std::array<float, 3> max) {
    // Block space to view space as the quads are placed: x mirrored, the block's middle at the origin.
    mTarget[0] = 0.5f - (min[0] + max[0]) / 2;
    mTarget[1] = (min[1] + max[1]) / 2 - 0.5f;
    mTarget[2] = (min[2] + max[2]) / 2 - 0.5f;
    float const dx = max[0] - min[0], dy = max[1] - min[1], dz = max[2] - min[2];
    mDist          = std::clamp(std::sqrt(dx * dx + dy * dy + dz * dz) * 1.5f + 1.f, 1.2f, 24.f); // the whole box, from any side
}
void Preview3D::resetCamera() {
    mYaw = -2.4f, mPitch = 0.5f, mDist = 3.2f;
    mTarget[0] = mTarget[1] = mTarget[2] = 0;
}
void Preview3D::setView(float yaw, float pitch) { mYaw = yaw, mPitch = std::clamp(pitch, -1.55f, 1.55f); }

void Preview3D::releaseTarget() {
    release(mColorSrv), release(mRtv), release(mColor), release(mDsv), release(mDepth);
    mWidth = mHeight = 0;
}

bool Preview3D::ensureTarget(int width, int height) {
    if (width == mWidth && height == mHeight && mRtv) return true;
    releaseTarget();
    D3D11_TEXTURE2D_DESC d{};
    d.Width = UINT(width), d.Height = UINT(height), d.MipLevels = 1, d.ArraySize = 1;
    d.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(mDevice->CreateTexture2D(&d, nullptr, &mColor))) return false;
    mDevice->CreateRenderTargetView(mColor, nullptr, &mRtv);
    mDevice->CreateShaderResourceView(mColor, nullptr, &mColorSrv);
    d.Format    = DXGI_FORMAT_D24_UNORM_S8_UINT;
    d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(mDevice->CreateTexture2D(&d, nullptr, &mDepth))) return false;
    mDevice->CreateDepthStencilView(mDepth, nullptr, &mDsv);
    mWidth = width, mHeight = height;
    return mRtv && mColorSrv && mDsv;
}

bool Preview3D::translucent(java::Image const* image) {
    if (!image || image->empty()) return false;
    auto [it, fresh] = mTranslucent.try_emplace(image, false);
    if (fresh)
        for (uint32_t const p : image->pixels)
            if (uint32_t const a = p >> 24; a > 25 && a < 250) { // clearer ones are cut away by the shader
                it->second = true;
                break;
            }
    return it->second;
}

std::array<float, 3> Preview3D::eyeNow() const {
    float const cy = std::cos(mYaw), sy = std::sin(mYaw), cp = std::cos(mPitch), sp = std::sin(mPitch);
    return {mTarget[0] + mDist * cp * sy, mTarget[1] + mDist * sp, mTarget[2] - mDist * cp * cy};
}

void Preview3D::rebuild() {
    static constexpr float kShade[6] = {0.5f, 1.0f, 0.8f, 0.8f, 0.6f, 0.6f};
    std::vector<Vertex>    verts;
    mBatches.clear();
    // Solid faces grouped by texture so each picture is one draw; see-through ones after them,
    // far to near from where the camera is now, so the ones behind show through the ones in front.
    std::vector<size_t> order, clear;
    for (size_t i = 0; i < mQuads.size(); ++i) (translucent(mQuads[i].tex) ? clear : order).push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return mQuads[a].tex < mQuads[b].tex; });
    mSortEye        = eyeNow();
    mHasTranslucent = !clear.empty();
    auto distance   = [&](size_t qi) {
        float c[3]{};
        for (int k = 0; k < 4; ++k) {
            auto const p = place(mQuads[qi], k);
            for (int i = 0; i < 3; ++i) c[i] += p[size_t(i)] / 4;
        }
        float d = 0;
        for (int i = 0; i < 3; ++i) d += (c[i] - mSortEye[size_t(i)]) * (c[i] - mSortEye[size_t(i)]);
        return d;
    };
    std::vector<std::pair<float, size_t>> byDistance;
    for (size_t qi : clear) byDistance.push_back({distance(qi), qi});
    std::stable_sort(byDistance.begin(), byDistance.end(), [](auto const& a, auto const& b) { return a.first > b.first; });
    size_t const solid = order.size();
    for (auto const& [d, qi] : byDistance) order.push_back(qi);
    mOpaqueBatches = 0;
    for (size_t at = 0; at < order.size(); ++at) {
        size_t const qi = order[at];
        if (at == solid) mOpaqueBatches = mBatches.size(), mBatches.push_back({}), mBatches.back().first = UINT(verts.size());
        Quad const&               q   = mQuads[qi];
        ID3D11ShaderResourceView* srv = srvFor(q.tex);
        ID3D11ShaderResourceView *srvN = mFlatNormal, *srvS = mPlainSpecular;
        if (auto const m = mMaps.find(q.tex); m != mMaps.end()) {
            if (m->second.first && !m->second.first->empty()) srvN = srvFor(m->second.first);
            if (m->second.second && !m->second.second->empty()) srvS = srvFor(m->second.second);
        }
        if (mBatches.empty() || mBatches.back().srv != srv || mBatches.back().srvN != srvN || mBatches.back().srvS != srvS)
            mBatches.push_back({srv, srvN, srvS, UINT(verts.size()), 0});
        float const shade = q.dir >= 0 && q.dir < 6 ? kShade[q.dir] : 0.8f;
        float const r = float((q.tint >> 16) & 0xFF) / 255.f, g = float((q.tint >> 8) & 0xFF) / 255.f, b = float(q.tint & 0xFF) / 255.f;
        float const vs = frameScale(q.tex);
        auto const  fr = mFrames.find(q.tex);
        float const f0 = fr != mFrames.end() ? float(fr->second) : 0.f;
        // The face's normal and which way its picture runs (for the lit view's normal maps).
        std::array<float, 3> P[4];
        float                U[4], Vv[4];
        for (int k = 0; k < 4; ++k) P[k] = place(q, k), U[k] = q.uv[size_t(k * 2)], Vv[k] = q.uv[size_t(k * 2 + 1)];
        float e1[3], e2[3];
        for (int i = 0; i < 3; ++i) e1[i] = P[1][size_t(i)] - P[0][size_t(i)], e2[i] = P[2][size_t(i)] - P[0][size_t(i)];
        float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        float const nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (float& x : n) x = nl > 1e-9f ? x / nl : 0.f;
        float const du1 = U[1] - U[0], dv1 = Vv[1] - Vv[0], du2 = U[2] - U[0], dv2 = Vv[2] - Vv[0];
        float const det = du1 * dv2 - du2 * dv1;
        float       tu[3]{}, tv[3]{};
        if (std::abs(det) > 1e-9f)
            for (int i = 0; i < 3; ++i) tu[i] = (e1[i] * dv2 - e2[i] * dv1) / det, tv[i] = (e2[i] * du1 - e1[i] * du2) / det;
        for (int k : {0, 1, 2, 0, 2, 3}) {
            Vertex v{};
            auto const& p = P[k];
            v.p[0] = p[0], v.p[1] = p[1], v.p[2] = p[2];
            v.uv[0] = q.uv[size_t(k * 2)], v.uv[1] = (q.uv[size_t(k * 2 + 1)] + f0) * vs;
            v.c[0] = r, v.c[1] = g, v.c[2] = b, v.c[3] = 1;
            v.n[0] = n[0], v.n[1] = n[1], v.n[2] = n[2], v.n[3] = shade;
            for (int i = 0; i < 3; ++i) v.tu[i] = tu[i], v.tv[i] = tv[i];
            verts.push_back(v);
        }
        mBatches.back().count += 6;
    }
    if (solid == order.size()) mOpaqueBatches = mBatches.size();
    auto line = [&](std::array<float, 3> a, std::array<float, 3> b, float red, float green, float blue, float alpha) {
        for (auto const& e : {a, b}) {
            Vertex v{};
            v.p[0] = e[0], v.p[1] = e[1], v.p[2] = e[2];
            v.c[0] = red, v.c[1] = green, v.c[2] = blue, v.c[3] = alpha;
            v.n[3] = 1; // lines: no normal, unshaded
            verts.push_back(v);
        }
    };
    // The ground grid: a 3x3 block floor under the block, one line per 1/16 on the middle block.
    mGridFirst = UINT(verts.size());
    if (mOptions.grid && mOptions.floor > 0) { // a plain floor of whole blocks
        int const n = mOptions.floor, lo = -(n / 2), hi = lo + n;
        for (int i = lo; i <= hi; ++i) {
            float const t = float(i) - 0.5f, a = float(lo) - 0.5f, b = float(hi) - 0.5f;
            line({t, -0.501f, a}, {t, -0.501f, b}, 1, 1, 1, 0.4f);
            line({a, -0.501f, t}, {b, -0.501f, t}, 1, 1, 1, 0.4f);
        }
    } else if (mOptions.grid) {
        for (int i = -1; i <= 2; ++i) {
            float const t = float(i) - 0.5f;
            line({t, -0.501f, -1.5f}, {t, -0.501f, 1.5f}, 1, 1, 1, 0.55f);
            line({-1.5f, -0.501f, t}, {1.5f, -0.501f, t}, 1, 1, 1, 0.55f);
        }
        for (int i = 1; i < 16; ++i) {
            float const t = float(i) / 16.f - 0.5f;
            line({t, -0.501f, -0.5f}, {t, -0.501f, 0.5f}, 1, 1, 1, 0.18f);
            line({-0.5f, -0.501f, t}, {0.5f, -0.501f, t}, 1, 1, 1, 0.18f);
        }
    }
    mGridCount = UINT(verts.size()) - mGridFirst;
    // The block's own cell, faintly, so parts that hang in the air have a frame.
    mOutlineFirst = UINT(verts.size());
    if (mOptions.outline)
        for (float a : {-0.5f, 0.5f})
            for (float b : {-0.5f, 0.5f}) {
                line({-0.5f, a, b}, {0.5f, a, b}, 1, 1, 1, 0.22f);
                line({a, -0.5f, b}, {a, 0.5f, b}, 1, 1, 1, 0.22f);
                line({a, b, -0.5f}, {a, b, 0.5f}, 1, 1, 1, 0.22f);
            }
    mOutlineCount = UINT(verts.size()) - mOutlineFirst;
    // X (east, red), Y (up, green), Z (south, blue) from the block's corner.
    mAxisFirst = UINT(verts.size());
    if (mOptions.axes) {
        std::array<float, 3> const o{0.5f, -0.5f, -0.5f}; // Minecraft (0,0,0) in view space
        line(o, {o[0] - 1.6f, o[1], o[2]}, 0.95f, 0.3f, 0.3f, 1);
        line(o, {o[0], o[1] + 1.6f, o[2]}, 0.4f, 0.9f, 0.35f, 1);
        line(o, {o[0], o[1], o[2] + 1.6f}, 0.35f, 0.55f, 1.f, 1);
    }
    mAxisCount = UINT(verts.size()) - mAxisFirst;
    // The picked face, drawn over everything.
    mLightFirst = UINT(verts.size());
    if (mHighlight >= 0 && size_t(mHighlight) < mQuads.size())
        for (int k = 0; k < 4; ++k) line(place(mQuads[size_t(mHighlight)], k), place(mQuads[size_t(mHighlight)], (k + 1) % 4), 1.f, 0.91f, 0.4f, 1);
    if (mBoxOn) {
        auto const P = [](float x, float y, float z) { return std::array<float, 3>{0.5f - x, y - 0.5f, z - 0.5f}; };
        auto const& a = mBoxMin;
        auto const& b = mBoxMax;
        for (float y : {a[1], b[1]}) {
            line(P(a[0], y, a[2]), P(b[0], y, a[2]), 0.3f, 0.85f, 1.f, 1);
            line(P(b[0], y, a[2]), P(b[0], y, b[2]), 0.3f, 0.85f, 1.f, 1);
            line(P(b[0], y, b[2]), P(a[0], y, b[2]), 0.3f, 0.85f, 1.f, 1);
            line(P(a[0], y, b[2]), P(a[0], y, a[2]), 0.3f, 0.85f, 1.f, 1);
        }
        for (float x : {a[0], b[0]})
            for (float z : {a[2], b[2]}) line(P(x, a[1], z), P(x, b[1], z), 0.3f, 0.85f, 1.f, 1);
    }
    mLightCount = UINT(verts.size()) - mLightFirst;

    if (verts.size() > mVertexCap) {
        release(mVertices);
        mVertexCap = UINT(verts.size() + 1024);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth      = mVertexCap * sizeof(Vertex);
        bd.Usage          = D3D11_USAGE_DYNAMIC;
        bd.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(mDevice->CreateBuffer(&bd, nullptr, &mVertices))) mVertexCap = 0;
    }
    D3D11_MAPPED_SUBRESOURCE map{};
    if (mVertices && SUCCEEDED(mContext->Map(mVertices, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        std::memcpy(map.pData, verts.data(), verts.size() * sizeof(Vertex));
        mContext->Unmap(mVertices, 0);
    }
    mDirty = false;
}

ImTextureID Preview3D::render(int width, int height) {
    width = std::max(width, 8), height = std::max(height, 8);
    if (!ensureTarget(width, height)) return ImTextureID(0);
    if (mHasTranslucent) { // the camera moved: the see-through faces are put in order again
        auto const e = eyeNow();
        if (std::abs(e[0] - mSortEye[0]) + std::abs(e[1] - mSortEye[1]) + std::abs(e[2] - mSortEye[2]) > 1e-4f) mDirty = true;
    }
    if (mDirty) rebuild();

    // Camera: orbit around the block's centre (left-handed, y up).
    float const cy = std::cos(mYaw), sy = std::sin(mYaw), cp = std::cos(mPitch), sp = std::sin(mPitch);
    float const eye[3] = {mTarget[0] + mDist * cp * sy, mTarget[1] + mDist * sp, mTarget[2] - mDist * cp * cy};
    float       f[3]   = {mTarget[0] - eye[0], mTarget[1] - eye[1], mTarget[2] - eye[2]};
    float const fl     = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (float& x : f) x /= fl;
    float r[3] = {f[2], 0, -f[0]}; // up x forward, up = (0,1,0)
    float rl   = std::sqrt(r[0] * r[0] + r[2] * r[2]);
    if (rl < 1e-5f) r[0] = 1, rl = 1;
    r[0] /= rl, r[2] /= rl;
    float const u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    auto        dot  = [](float const* a, float const* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    Mat         view;
    for (int i = 0; i < 3; ++i) view.m[i][0] = r[i], view.m[i][1] = u[i], view.m[i][2] = f[i];
    view.m[3][0] = -dot(r, eye), view.m[3][1] = -dot(u, eye), view.m[3][2] = -dot(f, eye), view.m[3][3] = 1;
    float const aspect = float(width) / float(height), fov = 0.75f, zn = 0.05f, zf = 50.f;
    float const ys     = 1.f / std::tan(fov / 2);
    Mat         proj;
    proj.m[0][0] = ys / aspect, proj.m[1][1] = ys, proj.m[2][2] = zf / (zf - zn), proj.m[2][3] = 1, proj.m[3][2] = -zn * zf / (zf - zn);
    Mat const mvp = mul(view, proj);
    std::memcpy(&mMvp, &mvp, sizeof(mvp));
    for (int i = 0; i < 3; ++i) mEye[i] = eye[i], mRight[i] = r[i], mUp[i] = u[i], mFwd[i] = f[i];
    mAspect = aspect, mYs = ys;

    D3D11_MAPPED_SUBRESOURCE map{};
    if (SUCCEEDED(mContext->Map(mConstants, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        float extra[48]{};
        float const l[8] = {mLight[0], mLight[1], mLight[2], mLight[3], eye[0], eye[1], eye[2], mLit ? 1.f : 0.f};
        std::memcpy(extra, l, sizeof(l));
        auto const& L  = mLighting;
        size_t const n = std::min<size_t>(L.points.size(), 4);
        float const  c[8] = {L.color[0], L.color[1], L.color[2], L.wet, L.ambient[0], L.ambient[1], L.ambient[2], float(n)};
        std::memcpy(extra + 8, c, sizeof(c));
        for (size_t i = 0; i < n; ++i) {
            auto const& p = L.points[i];
            float const pos[4] = {p.pos[0], p.pos[1], p.pos[2], p.radius}, col[4] = {p.color[0], p.color[1], p.color[2], p.power};
            std::memcpy(extra + 16 + i * 4, pos, sizeof(pos));
            std::memcpy(extra + 32 + i * 4, col, sizeof(col));
        }
        std::memcpy(map.pData, &mvp, sizeof(mvp));
        std::memcpy(static_cast<char*>(map.pData) + sizeof(mvp), extra, sizeof(extra));
        mContext->Unmap(mConstants, 0);
    }

    float const clear[4] = {mOptions.background[0], mOptions.background[1], mOptions.background[2], 1};
    mContext->ClearRenderTargetView(mRtv, clear);
    mContext->ClearDepthStencilView(mDsv, D3D11_CLEAR_DEPTH, 1, 0);
    mContext->OMSetRenderTargets(1, &mRtv, mDsv);
    D3D11_VIEWPORT vp{0, 0, float(width), float(height), 0, 1};
    mContext->RSSetViewports(1, &vp);
    mContext->RSSetState(mRaster);
    mContext->OMSetDepthStencilState(mDepthState, 0);
    float const blendFactor[4] = {};
    mContext->OMSetBlendState(mBlend, blendFactor, 0xFFFFFFFF);
    mContext->IASetInputLayout(mLayout);
    UINT const stride = sizeof(Vertex), offset = 0;
    mContext->IASetVertexBuffers(0, 1, &mVertices, &stride, &offset);
    mContext->VSSetShader(mVs, nullptr, 0);
    mContext->VSSetConstantBuffers(0, 1, &mConstants);
    mContext->PSSetConstantBuffers(0, 1, &mConstants);
    mContext->PSSetShader(mPs, nullptr, 0);
    mContext->PSSetSamplers(0, 1, &mSampler);
    mContext->GSSetShader(nullptr, nullptr, 0);
    if (mVertices) {
        mContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        mContext->PSSetShaderResources(0, 1, &mWhite);
        if (mGridCount) mContext->Draw(mGridCount, mGridFirst);
        if (mOutlineCount) mContext->Draw(mOutlineCount, mOutlineFirst);
        if (mAxisCount) mContext->Draw(mAxisCount, mAxisFirst);
        mContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for (size_t i = 0; i < mBatches.size(); ++i) {
            auto const& b = mBatches[i];
            if (i == mOpaqueBatches) mContext->OMSetDepthStencilState(mDepthNoWrite, 0);
            if (!b.count) continue;
            ID3D11ShaderResourceView* views[3] = {b.srv, b.srvN, b.srvS};
            mContext->PSSetShaderResources(0, 3, views);
            mContext->Draw(b.count, b.first);
        }
        mContext->OMSetDepthStencilState(mDepthState, 0);
        if (mLightCount) {
            mContext->OMSetDepthStencilState(mNoDepth, 0);
            mContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            mContext->PSSetShaderResources(0, 1, &mWhite);
            mContext->Draw(mLightCount, mLightFirst);
        }
    }
    ID3D11RenderTargetView* none = nullptr;
    mContext->OMSetRenderTargets(1, &none, nullptr);
    return ImTextureID(mColorSrv);
}

Preview3D::Hit Preview3D::pickAt(float x, float y, bool solidOnly) const {
    Hit hit;
    if (mWidth <= 0 || mHeight <= 0) return hit;
    float const nx = 2.f * x / float(mWidth) - 1.f, ny = 1.f - 2.f * y / float(mHeight);
    float       d[3];
    for (int i = 0; i < 3; ++i) d[i] = mRight[i] * nx * mAspect / mYs + mUp[i] * ny / mYs + mFwd[i];
    auto sub   = [](std::array<float, 3> a, std::array<float, 3> b) { return std::array<float, 3>{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    auto cross = [](std::array<float, 3> a, std::array<float, 3> b) {
        return std::array<float, 3>{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    };
    auto dot = [](std::array<float, 3> a, std::array<float, 3> b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    std::array<float, 3> const o{mEye[0], mEye[1], mEye[2]}, dir{d[0], d[1], d[2]};
    float                      bestT = 1e30f, bestArea = 1e30f;
    for (size_t qi = 0; qi < mQuads.size(); ++qi) {
        Quad const& q = mQuads[qi];
        for (auto const& tri : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}}) {
            auto const p0 = place(q, tri[0]), p1 = place(q, tri[1]), p2 = place(q, tri[2]);
            auto const e1 = sub(p1, p0), e2 = sub(p2, p0);
            auto const h  = cross(dir, e2);
            float const a = dot(e1, h);
            if (std::abs(a) < 1e-8f) continue;
            float const f  = 1.f / a;
            auto const  s  = sub(o, p0);
            float const bu = f * dot(s, h);
            if (bu < 0 || bu > 1) continue;
            auto const  qv = cross(s, e1);
            float const bv = f * dot(dir, qv);
            if (bv < 0 || bu + bv > 1) continue;
            float const t = f * dot(e2, qv);
            // Faces in one plane (a decal on a face): the smaller one is the one on top.
            auto const  ab   = cross(sub(place(q, 1), place(q, 0)), sub(place(q, 3), place(q, 0)));
            float const area = std::sqrt(dot(ab, ab));
            bool const  tie  = std::abs(t - bestT) < 2e-3f;
            if (t <= 0 || (tie ? area >= bestArea : t >= bestT)) continue;
            // See-through pixels do not count (as they are not drawn).
            float const w0 = 1 - bu - bv;
            float const u  = w0 * q.uv[size_t(tri[0] * 2)] + bu * q.uv[size_t(tri[1] * 2)] + bv * q.uv[size_t(tri[2] * 2)];
            float const v  = (w0 * q.uv[size_t(tri[0] * 2 + 1)] + bu * q.uv[size_t(tri[1] * 2 + 1)] + bv * q.uv[size_t(tri[2] * 2 + 1)]) * frameScale(q.tex);
            if (solidOnly && q.tex && !q.tex->empty()) {
                int const tx = std::clamp(int(u * float(q.tex->width)), 0, q.tex->width - 1);
                int const ty = std::clamp(int(v * float(q.tex->height)), 0, q.tex->height - 1);
                if ((q.tex->at(tx, ty) >> 24) < 26) continue;
            }
            bestT    = t;
            bestArea = area;
            hit.quad = int(qi);
            hit.u    = u;
            hit.v    = v;
        }
    }
    return hit;
}

bool Preview3D::project(float x, float y, float z, ImVec2& out) const {
    float const p[4] = {0.5f - x, y - 0.5f, z - 0.5f, 1};
    float       c[4]{};
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) c[j] += p[i] * mMvp.m[i][j];
    if (c[3] <= 1e-4f) return false;
    out = {(c[0] / c[3] * 0.5f + 0.5f) * float(mWidth), (0.5f - c[1] / c[3] * 0.5f) * float(mHeight)};
    return true;
}

ImVec2 Preview3D::screenDir(float x, float y, float z) const {
    float const v[3] = {-x, y, z}; // view space
    return {v[0] * mRight[0] + v[1] * mRight[1] + v[2] * mRight[2], -(v[0] * mUp[0] + v[1] * mUp[1] + v[2] * mUp[2])};
}

} // namespace tessera::studio
