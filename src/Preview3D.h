// Tessera Studio - the 3D view of a block: the baked rule's quads drawn with D3D11 into a texture
// that the ImGui window shows, with an orbit camera and face picking.
#pragma once

#include "PackKit.h"

#include <d3d11.h>
#include <imgui.h>

#include <array>
#include <map>
#include <vector>

namespace tessera::studio {

class Preview3D {
public:
    bool init(ID3D11Device* device, ID3D11DeviceContext* context);
    void shutdown();

    // What to draw (copied; the textures must stay alive until the next setQuads/clearTextures).
    void setQuads(std::vector<Quad> const& quads);
    std::vector<Quad> const& quads() const { return mQuads; }
    // Drops every uploaded texture (call between frames, before the pictures change).
    void clearTextures();

    // Draws into a w x h target and returns it for ImGui::Image.
    ImTextureID render(int width, int height);

    // A texture for ImGui (thumbnails), uploaded once per picture.
    ImTextureID texture(java::Image const* image);
    // Drops the texture made for an image (before the image goes away or its pixels change).
    void forget(java::Image const* image);

    // The quad under a point of the last rendered view (pixels from its top-left) and where on its
    // picture (0..1, first frame of animated strips), or quad -1.
    struct Hit {
        int   quad = -1;
        float u = 0, v = 0;
    };
    Hit  pickAt(float x, float y, bool solidOnly = true) const;
    int  pick(float x, float y) const { return pickAt(x, y).quad; }
    // A point in block space (Minecraft's axes, 0..1 is the block) on the last view, in pixels.
    bool project(float x, float y, float z, ImVec2& out) const;
    // A Minecraft direction as seen on screen (x right, y down).
    ImVec2 screenDir(float x, float y, float z) const;
    // A picture changed: upload it again (flush() between frames).
    void refresh(java::Image const* image) { mRefresh.push_back(image); }
    void flush();
    void setHighlight(int quad);
    // Which frame of each animated strip to show (pictures not listed: the first).
    void setFrames(std::map<java::Image const*, int> frames) {
        if (frames == mFrames) return;
        mFrames = std::move(frames);
        mDirty  = true;
    }
    int frameOf(java::Image const* image) const {
        auto it = mFrames.find(image);
        return it == mFrames.end() ? 0 : it->second;
    }
    // Shader maps per picture (labPBR normal "_n", specular "_s"; either may be null) for the lit view.
    void setMaps(std::map<java::Image const*, std::pair<java::Image const*, java::Image const*>> maps);
    // The lit view (view space: x west, y up, z south, the block's centre at 0): a sun or moon from
    // `dir`, the sky's colour all round, wet ground in the rain and up to 4 lamps; off, faces are
    // shaded flat.
    struct Lighting {
        bool                 on = false;
        std::array<float, 3> dir{0.4f, 0.8f, -0.45f};
        float                strength = 1;
        std::array<float, 3> color{1, 1, 1};
        float                wet = 0;
        std::array<float, 3> ambient{0.75f, 0.8f, 0.9f};
        struct Point {
            std::array<float, 3> pos;
            float                radius = 3;
            std::array<float, 3> color{1, 1, 1};
            float                power = 1;
        };
        std::vector<Point> points;
    };
    void setLighting(Lighting const& l);
    // The mouse's ray in view space (pixels from the last view's top-left).
    bool ray(float x, float y, std::array<float, 3>& origin, std::array<float, 3>& dir) const;
    // A point in view space on the last view, in pixels.
    bool projectView(std::array<float, 3> const& p, ImVec2& out) const;
    // A box drawn over everything (block space 0..1), e.g. the selected model element.
    void setBox(bool on, std::array<float, 3> min = {}, std::array<float, 3> max = {});
    int  highlight() const { return mHighlight; }

    // Mouse movement in pixels; the view follows the drag (the block turns the way the mouse goes).
    void orbit(float dx, float dy);
    void pan(float dx, float dy); // pixels
    void zoom(float wheel);
    void resetCamera();
    void setView(float yaw, float pitch);
    // The camera as it is, to put back later (another view that shares this preview).
    struct Camera {
        float yaw = -2.4f, pitch = 0.5f, dist = 3.2f;
        float target[3]{};
    };
    Camera camera() const { return {mYaw, mPitch, mDist, {mTarget[0], mTarget[1], mTarget[2]}}; }
    void   setCamera(Camera const& c);
    // Looks at a box (block space), far enough to see all of it.
    void frame(std::array<float, 3> min, std::array<float, 3> max);

    struct Options {
        std::array<float, 3> background{0.11f, 0.115f, 0.125f};
        bool                 grid        = true;
        bool                 outline     = true;
        float                sensitivity = 1.f;
        bool                 invertX     = false;
        bool                 invertY     = false;
        bool                 axes        = true;
        int                  floor       = 0; // >0: a floor this many blocks across instead of the 3x3 one with 1/16 lines
    };
    void setOptions(Options const& o);

    // Pictures drawn by ImGui between pixelArt(dl, true) and pixelArt(dl, false) keep sharp pixels.
    static void pixelArt(ImDrawList* dl, bool on);

private:
    struct Vertex {
        float p[3];
        float uv[2];
        float c[4];
        float n[4]; // the face normal; w its flat shade
        float tu[3], tv[3];
    };
    struct Batch {
        ID3D11ShaderResourceView* srv   = nullptr;
        ID3D11ShaderResourceView* srvN  = nullptr;
        ID3D11ShaderResourceView* srvS  = nullptr;
        UINT                      first = 0, count = 0;
    };

    ID3D11ShaderResourceView* srvFor(java::Image const* image);
    bool                      ensureTarget(int width, int height);
    void                      releaseTarget();
    void                      rebuild();
    bool                      translucent(java::Image const* image); // has see-through-but-not-clear pixels
    std::array<float, 3>      eyeNow() const;

    ID3D11Device*                                           mDevice{};
    ID3D11DeviceContext*                                    mContext{};
    ID3D11VertexShader*                                     mVs{};
    ID3D11PixelShader*                                      mPs{};
    ID3D11InputLayout*                                      mLayout{};
    ID3D11Buffer*                                           mConstants{};
    ID3D11Buffer*                                           mVertices{};
    UINT                                                    mVertexCap = 0;
    ID3D11SamplerState*                                     mSampler{};
    ID3D11RasterizerState*                                  mRaster{};
    ID3D11DepthStencilState*                                mDepthState{};
    ID3D11DepthStencilState*                                mNoDepth{};
    ID3D11DepthStencilState*                                mDepthNoWrite{}; // translucent faces: tested, not written
    ID3D11BlendState*                                       mBlend{};
    ID3D11ShaderResourceView*                               mWhite{};
    ID3D11ShaderResourceView*                               mMissing{};
    ID3D11ShaderResourceView*                               mFlatNormal{};
    ID3D11ShaderResourceView*                               mPlainSpecular{};
    std::map<java::Image const*, std::pair<java::Image const*, java::Image const*>> mMaps;
    bool                                                    mLit = false;
    std::array<float, 4>                                    mLight{0.4f, 0.8f, -0.45f, 2.2f};
    Lighting                                                mLighting;
    std::map<java::Image const*, ID3D11ShaderResourceView*> mTextures;

    ID3D11Texture2D*          mColor{};
    ID3D11RenderTargetView*   mRtv{};
    ID3D11ShaderResourceView* mColorSrv{};
    ID3D11Texture2D*          mDepth{};
    ID3D11DepthStencilView*   mDsv{};
    int                       mWidth = 0, mHeight = 0;

    std::vector<Quad>  mQuads;
    std::map<java::Image const*, int> mFrames;
    bool               mDirty = true;
    std::vector<Batch> mBatches;
    size_t             mOpaqueBatches = 0; // the rest are translucent, far to near
    std::map<java::Image const*, bool> mTranslucent;
    bool               mHasTranslucent = false;
    std::array<float, 3> mSortEye{};
    UINT                            mAxisFirst = 0, mAxisCount = 0;
    std::vector<java::Image const*> mRefresh;
    float                           mTarget[3]{};
    UINT               mGridFirst = 0, mGridCount = 0, mOutlineFirst = 0, mOutlineCount = 0, mLightFirst = 0, mLightCount = 0;
    int                mHighlight = -1;
    bool               mBoxOn     = false;
    std::array<float, 3> mBoxMin{}, mBoxMax{};
    Options            mOptions;

    float mYaw = -2.4f, mPitch = 0.5f, mDist = 3.2f;
    // The last view, for picking.
    struct Mat4 {
        float m[4][4]{};
    };
    Mat4  mMvp;
    float mEye[3]{}, mRight[3]{}, mUp[3]{}, mFwd[3]{}, mAspect = 1, mYs = 1;
};

} // namespace tessera::studio
