#include "Painter.h"
#include "Hint.h"

#include "Preview3D.h"
#include "StudioText.h"

#include "ui/Fonts.h"
#include "ui/OreTheme.h"

#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <optional>

namespace tessera::studio {

namespace ore   = tessera::ui::ore;
namespace fonts = tessera::ui::fonts;

namespace {

uint32_t pack(float const c[4]) {
    auto b = [](float v) { return uint32_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
    return b(c[0]) | (b(c[1]) << 8) | (b(c[2]) << 16) | (b(c[3]) << 24);
}
ImU32 toIm(uint32_t rgba) { return rgba; } // both are R in the low byte

// "#RRGGBB" or "#RRGGBBAA", with or without the "#"; the short "RGB" and "RGBA" too, once typing is `done`.
std::optional<uint32_t> colorOfHex(std::string_view s, bool done) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '#')) s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    bool const brief = s.size() == 3 || s.size() == 4;
    if (brief ? !done : s.size() != 6 && s.size() != 8) return std::nullopt;
    uint32_t out = 0xFF000000u;
    for (size_t i = 0; i < s.size() / (brief ? 1 : 2); ++i) {
        uint32_t v = 0;
        for (char const c : {s[brief ? i : i * 2], s[brief ? i : i * 2 + 1]}) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return std::nullopt;
            v = v * 16 + uint32_t(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
        }
        out = (out & ~(0xFFu << (8 * i))) | (v << (8 * i));
    }
    return out;
}

// The Windows clipboard as a picture (32-bit DIB, which other programs read and write).
void clipboardPut(java::Image const& img) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    size_t const bytes = sizeof(BITMAPINFOHEADER) + size_t(img.width) * size_t(img.height) * 4;
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        auto* p = static_cast<uint8_t*>(GlobalLock(h));
        BITMAPINFOHEADER bi{sizeof(bi)};
        bi.biWidth = img.width, bi.biHeight = img.height, bi.biPlanes = 1, bi.biBitCount = 32, bi.biCompression = BI_RGB;
        std::memcpy(p, &bi, sizeof(bi));
        auto* px = reinterpret_cast<uint32_t*>(p + sizeof(bi));
        for (int y = 0; y < img.height; ++y)
            for (int x = 0; x < img.width; ++x) {
                uint32_t const c = img.at(x, img.height - 1 - y); // bottom-up, BGRA
                px[size_t(y) * size_t(img.width) + size_t(x)] = (c & 0xFF00FF00u) | ((c & 0xFF) << 16) | ((c >> 16) & 0xFF);
            }
        GlobalUnlock(h);
        if (!SetClipboardData(CF_DIB, h)) GlobalFree(h);
    }
    CloseClipboard();
}

std::optional<java::Image> clipboardGet() {
    if (!IsClipboardFormatAvailable(CF_DIB) || !OpenClipboard(nullptr)) return std::nullopt;
    std::optional<java::Image> out;
    if (HANDLE h = GetClipboardData(CF_DIB))
        if (auto const* p = static_cast<uint8_t const*>(GlobalLock(h))) {
            auto const* bi = reinterpret_cast<BITMAPINFOHEADER const*>(p);
            int const   w = bi->biWidth, hgt = std::abs(bi->biHeight), bpp = bi->biBitCount;
            bool const  bottomUp = bi->biHeight > 0;
            size_t      offset   = bi->biSize + (bi->biCompression == BI_BITFIELDS ? 12 : 0) + size_t(bi->biClrUsed) * 4;
            if (w > 0 && hgt > 0 && w <= 1024 && hgt <= 1024 && (bpp == 32 || bpp == 24) && (bi->biCompression == BI_RGB || bi->biCompression == BI_BITFIELDS)) {
                java::Image img;
                img.width = w, img.height = hgt;
                img.pixels.resize(size_t(w) * size_t(hgt));
                size_t const stride = ((size_t(w) * size_t(bpp) + 31) / 32) * 4;
                bool         anyAlpha = false;
                for (int y = 0; y < hgt; ++y) {
                    uint8_t const* row = p + offset + size_t(bottomUp ? hgt - 1 - y : y) * stride;
                    for (int x = 0; x < w; ++x) {
                        uint8_t const* q = row + size_t(x) * size_t(bpp / 8);
                        uint32_t const a = bpp == 32 ? q[3] : 255;
                        anyAlpha |= a != 0;
                        img.pixels[size_t(y) * size_t(w) + size_t(x)] = uint32_t(q[2]) | (uint32_t(q[1]) << 8) | (uint32_t(q[0]) << 16) | (a << 24);
                    }
                }
                if (!anyAlpha) // many programs leave alpha at 0 in 32-bit copies
                    for (auto& c : img.pixels) c |= 0xFF000000u;
                out = std::move(img);
            }
            GlobalUnlock(h);
        }
    CloseClipboard();
    return out;
}

java::Image gClip; // what this program copied last
DWORD       gClipSeq = 0;

} // namespace

void Painter::open(std::string const& name, java::Image* image) {
    if (image == mImage && name == mName) return;
    close();
    mName  = name;
    mImage = image;
    mUndo.clear(), mRedo.clear();
    mHasSel = mFloating = false;
    mMeta   = Json();
    mMetaTouched = mPlaying = false;
    mFrame  = 0;
    mZoom   = 0;
    mAutoFit = true;
    mPan    = {0, 0};
    mDirty  = false;
}

void Painter::setArea(std::optional<std::array<float, 4>> area) {
    if (area == mArea) return;
    // The face's part moved where it was dragged: the view stays.
    bool const moved = mAreaHeld && area && mArea && (*area)[2] - (*area)[0] == (*mArea)[2] - (*mArea)[0] && (*area)[3] - (*area)[1] == (*mArea)[3] - (*mArea)[1];
    mAreaHeld = false, mAreaDX = mAreaDY = 0;
    mArea     = area;
    mAreaFit  = area.has_value() && !moved;
}

void Painter::close() {
    commitFloat();
    mImage = nullptr;
    mName.clear();
}

bool Painter::takeChanged() {
    bool const c = mChanged;
    mChanged     = false;
    return c;
}

void Painter::setColor(uint32_t c) {
    for (int i = 0; i < 4; ++i) mColor[i] = float((c >> (8 * i)) & 0xFF) / 255.f;
}
uint32_t Painter::color() const { return pack(mColor); }

uint32_t Painter::brushColor(bool rightButton) const {
    if (mTool == Tool::Eraser) return 0;
    (void)rightButton;
    return pack(mColor);
}

void Painter::rememberColor(uint32_t c) {
    std::erase(mRecent, c);
    mRecent.insert(mRecent.begin(), c);
    if (mRecent.size() > 16) mRecent.resize(16);
}

void Painter::pushUndo() {
    if (!mImage) return;
    mUndo.push_back({*mImage, mMeta, mFrame});
    if (mUndo.size() > 60) mUndo.erase(mUndo.begin());
    mRedo.clear();
}

void Painter::undo() {
    if (mUndo.empty() || !mImage) return;
    commitFloat();
    Snap s = std::move(mUndo.back());
    mUndo.pop_back();
    if (s.other) {
        if (!onOther || !onOther(false, s.other)) return undo();
        mRedo.push_back({*mImage, mMeta, mFrame, s.other});
        mAreaHeld = true, mAreaDX = mAreaDY = 0; // the face's area goes back: the view stays where it is
        return;
    }
    mRedo.push_back({*mImage, mMeta, mFrame});
    if (s.meta != mMeta) mMetaTouched = true;
    *mImage = std::move(s.image), mMeta = std::move(s.meta);
    mFrame  = std::clamp(s.frame, 0, frameCount() - 1);
    mChanged = mDirty = true;
}

void Painter::redo() {
    if (mRedo.empty() || !mImage) return;
    Snap s = std::move(mRedo.back());
    mRedo.pop_back();
    if (s.other) {
        if (!onOther || !onOther(true, s.other)) return redo();
        mUndo.push_back({*mImage, mMeta, mFrame, s.other});
        mAreaHeld = true, mAreaDX = mAreaDY = 0;
        return;
    }
    mUndo.push_back({*mImage, mMeta, mFrame});
    if (s.meta != mMeta) mMetaTouched = true;
    *mImage = std::move(s.image), mMeta = std::move(s.meta);
    mFrame  = std::clamp(s.frame, 0, frameCount() - 1);
    mChanged = mDirty = true;
}

// A column of square frames (as the game reads an animated picture), else one frame.
int Painter::frameHeight() const {
    if (!mImage || mImage->width <= 0) return 0;
    return mImage->height > mImage->width && mImage->height % mImage->width == 0 ? mImage->width : mImage->height;
}
int Painter::frameCount() const {
    int const h = frameHeight();
    return h > 0 ? std::max(1, mImage->height / h) : 1;
}
uint32_t& Painter::pix(int x, int y) { return mImage->pixels[size_t(y + mFrame * frameHeight()) * size_t(mImage->width) + size_t(x)]; }
uint32_t  Painter::px(int x, int y) const { return mImage->pixels[size_t(y + mFrame * frameHeight()) * size_t(mImage->width) + size_t(x)]; }

void Painter::put(int x, int y, uint32_t c) {
    if (!mImage || x < 0 || y < 0 || x >= mImage->width || y >= frameHeight()) return;
    if (mHasSel && (x < mSelX0 || x > mSelX1 || y < mSelY0 || y > mSelY1)) return; // painting stays inside a selection
    pix(x, y) = c;
}

void Painter::dab(int x, int y, uint32_t c) {
    int const r0 = -(mBrush - 1) / 2, r1 = mBrush / 2;
    for (int dy = r0; dy <= r1; ++dy)
        for (int dx = r0; dx <= r1; ++dx) {
            put(x + dx, y + dy, c);
            if (mMirror) put(mImage->width - 1 - (x + dx), y + dy, c);
        }
}

void Painter::fill(int x, int y, uint32_t c) {
    int const fh = frameHeight();
    if (!mImage || x < 0 || y < 0 || x >= mImage->width || y >= fh) return;
    uint32_t const from = px(x, y);
    if (from == c) return;
    std::vector<std::pair<int, int>> stack{{x, y}};
    while (!stack.empty()) {
        auto [px, py] = stack.back();
        stack.pop_back();
        if (px < 0 || py < 0 || px >= mImage->width || py >= fh || this->px(px, py) != from) continue;
        if (mHasSel && (px < mSelX0 || px > mSelX1 || py < mSelY0 || py > mSelY1)) continue;
        pix(px, py) = c;
        stack.push_back({px + 1, py}), stack.push_back({px - 1, py}), stack.push_back({px, py + 1}), stack.push_back({px, py - 1});
    }
}

void Painter::strokeBegin() {
    if (!mImage) return;
    commitFloat();
    mPlaying = false; // painting shows the frame painted
    if (mTool != Tool::Picker) pushUndo();
    mStroking = true;
    mLastX = mLastY = -1;
}

void Painter::strokeAt(int x, int y, bool rightButton) {
    if (!mImage || !mStroking) return;
    if (rightButton || mTool == Tool::Picker) { // pick the colour
        if (x >= 0 && y >= 0 && x < mImage->width && y < frameHeight()) setColor(px(x, y));
        return;
    }
    uint32_t const c = brushColor(false);
    if (mTool == Tool::Fill) {
        if (mLastX < 0) fill(x, y, c);
    } else if (mLastX < 0) dab(x, y, c);
    else { // a line from the last point, so fast strokes have no gaps
        int const n = std::max(std::abs(x - mLastX), std::abs(y - mLastY));
        for (int i = 1; i <= n; ++i)
            dab(mLastX + (x - mLastX) * i / n, mLastY + (y - mLastY) * i / n, c);
    }
    mLastX = x, mLastY = y;
    mChanged = mDirty = true;
}

void Painter::strokeEnd() {
    if (mStroking && mTool != Tool::Picker && mTool != Tool::Eraser) rememberColor(pack(mColor));
    mStroking = false;
}

void Painter::selectAll() {
    if (!mImage) return;
    commitFloat();
    mHasSel = true;
    mSelX0 = mSelY0 = 0;
    mSelX1 = mImage->width - 1, mSelY1 = frameHeight() - 1;
}

void Painter::clearSelection() {
    if (!mImage || !mHasSel) return;
    pushUndo();
    for (int y = mSelY0; y <= mSelY1; ++y)
        for (int x = mSelX0; x <= mSelX1; ++x) pix(x, y) = 0;
    mChanged = mDirty = true;
}

void Painter::copy(bool cut) {
    if (!mImage) return;
    commitFloat();
    int const x0 = mHasSel ? mSelX0 : 0, y0 = mHasSel ? mSelY0 : 0;
    int const x1 = mHasSel ? mSelX1 : mImage->width - 1, y1 = mHasSel ? mSelY1 : frameHeight() - 1;
    gClip.width = x1 - x0 + 1, gClip.height = y1 - y0 + 1;
    gClip.pixels.assign(size_t(gClip.width) * size_t(gClip.height), 0);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) gClip.pixels[size_t(y - y0) * size_t(gClip.width) + size_t(x - x0)] = px(x, y);
    clipboardPut(gClip);
    gClipSeq = GetClipboardSequenceNumber();
    if (cut) {
        bool const had = mHasSel;
        if (!had) selectAll();
        clearSelection();
        if (!had) mHasSel = false;
    }
}

void Painter::paste() {
    if (!mImage) return;
    commitFloat();
    // Another program's picture when the clipboard changed since this one copied.
    std::optional<java::Image> img;
    if (GetClipboardSequenceNumber() != gClipSeq) img = clipboardGet();
    if (!img && !gClip.empty()) img = gClip;
    if (!img) return;
    pushUndo();
    mFloat    = std::move(*img);
    mFloating = true;
    mFloatX   = mHasSel ? mSelX0 : 0;
    mFloatY   = mHasSel ? mSelY0 : 0;
    mTool     = Tool::Select;
    mChanged  = mDirty = true;
}

void Painter::pasteImage(java::Image img, int cx, int cy) {
    if (!mImage || img.empty()) return;
    if (img.height > img.width && img.height % img.width == 0) img.height = img.width, img.pixels.resize(size_t(img.width) * size_t(img.width)); // a strip: its first frame
    commitFloat();
    pushUndo();
    mFloat    = std::move(img);
    mFloating = true;
    mFloatX   = cx - mFloat.width / 2;
    mFloatY   = cy - mFloat.height / 2;
    mTool     = Tool::Move;
    mChanged  = mDirty = true;
}

void Painter::stamp(java::Image& on) const {
    int const fh = frameHeight();
    for (int y = 0; y < mFloat.height; ++y)
        for (int x = 0; x < mFloat.width; ++x) {
            int const tx = mFloatX + x, ty = mFloatY + y;
            if (tx < 0 || ty < 0 || tx >= on.width || ty >= fh) continue;
            uint32_t const c = mFloat.at(x, y);
            if ((c >> 24) == 0) continue;
            on.pixels[size_t(mFrame * fh + ty) * size_t(on.width) + size_t(tx)] = c;
        }
}

java::Image Painter::flattened() const {
    if (!mImage) return {};
    java::Image out = *mImage;
    if (mFloating) stamp(out);
    return out;
}

void Painter::commitFloat() {
    if (!mFloating || !mImage) return;
    stamp(*mImage);
    mHasSel = true;
    mSelX0 = std::max(0, mFloatX), mSelY0 = std::max(0, mFloatY);
    mSelX1 = std::min(mImage->width - 1, mFloatX + mFloat.width - 1), mSelY1 = std::min(frameHeight() - 1, mFloatY + mFloat.height - 1);
    mFloating = false;
    mChanged = mDirty = true;
}

void Painter::lift() {
    if (mFloating || !mHasSel || !mImage) return;
    pushUndo();
    mFloat.width = mSelX1 - mSelX0 + 1, mFloat.height = mSelY1 - mSelY0 + 1;
    mFloat.pixels.assign(size_t(mFloat.width) * size_t(mFloat.height), 0);
    for (int y = mSelY0; y <= mSelY1; ++y)
        for (int x = mSelX0; x <= mSelX1; ++x) {
            uint32_t& c                                                                       = pix(x, y);
            mFloat.pixels[size_t(y - mSelY0) * size_t(mFloat.width) + size_t(x - mSelX0)] = c;
            c                                                                                 = 0;
        }
    mFloatX = mSelX0, mFloatY = mSelY0;
    mFloating = true;
    mChanged = mDirty = true;
}

void Painter::nudge(int dx, int dy) {
    if (!mImage || (!mFloating && !mHasSel)) return;
    lift();
    mFloatX += dx, mFloatY += dy;
    mChanged = mDirty = true;
}

void Painter::flip(bool horizontal) {
    if (!mImage) return;
    if (mFloating) {
        java::Image o = mFloat;
        for (int y = 0; y < o.height; ++y)
            for (int x = 0; x < o.width; ++x)
                mFloat.pixels[size_t(y) * size_t(o.width) + size_t(x)] = horizontal ? o.at(o.width - 1 - x, y) : o.at(x, o.height - 1 - y);
        mChanged = mDirty = true;
        return;
    }
    pushUndo();
    java::Image const o   = *mImage;
    int const         off = mFrame * frameHeight();
    int const         x0 = mHasSel ? mSelX0 : 0, y0 = mHasSel ? mSelY0 : 0;
    int const         x1 = mHasSel ? mSelX1 : o.width - 1, y1 = mHasSel ? mSelY1 : frameHeight() - 1;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) pix(x, y) = horizontal ? o.at(x1 - (x - x0), y + off) : o.at(x, y1 - (y - y0) + off);
    mChanged = mDirty = true;
}

void Painter::rotate() {
    if (!mImage) return;
    if (mFloating) {
        java::Image const o = mFloat;
        mFloat.width = o.height, mFloat.height = o.width;
        for (int y = 0; y < mFloat.height; ++y)
            for (int x = 0; x < mFloat.width; ++x) mFloat.pixels[size_t(y) * size_t(mFloat.width) + size_t(x)] = o.at(y, o.height - 1 - x);
        mChanged = mDirty = true;
        return;
    }
    int const x0 = mHasSel ? mSelX0 : 0, y0 = mHasSel ? mSelY0 : 0;
    int const w = (mHasSel ? mSelX1 : mImage->width - 1) - x0 + 1, h = (mHasSel ? mSelY1 : frameHeight() - 1) - y0 + 1;
    if (w != h) return; // square areas only (the picture keeps its size)
    pushUndo();
    java::Image const o   = *mImage;
    int const         off = mFrame * frameHeight();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) pix(x0 + x, y0 + y) = o.at(x0 + y, y0 + h - 1 - x + off);
    mChanged = mDirty = true;
}

void Painter::shortcuts(std::function<void()> const& save) {
    if (!mImage) return;
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;
    bool const ctrl = io.KeyCtrl;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z)) io.KeyShift ? redo() : undo();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y)) redo();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C)) copy(false);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_X)) copy(true);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V)) paste();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A)) selectAll();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S)) save();
    if (ctrl) return;
    if (ImGui::IsKeyPressed(ImGuiKey_B)) mTool = Tool::Pencil;
    if (ImGui::IsKeyPressed(ImGuiKey_E)) mTool = Tool::Eraser;
    if (ImGui::IsKeyPressed(ImGuiKey_G)) mTool = Tool::Fill;
    if (ImGui::IsKeyPressed(ImGuiKey_I)) mTool = Tool::Picker;
    if (ImGui::IsKeyPressed(ImGuiKey_M)) mTool = Tool::Select;
    if (ImGui::IsKeyPressed(ImGuiKey_V)) mTool = Tool::Move;
    if (frameCount() > 1) {
        if (ImGui::IsKeyPressed(ImGuiKey_Comma)) showFrame((mFrame + frameCount() - 1) % frameCount());
        if (ImGui::IsKeyPressed(ImGuiKey_Period)) showFrame((mFrame + 1) % frameCount());
    }
    if (mFloating || mHasSel) { // arrows move the selected pixels (Shift: 4 at a time)
        int const step = io.KeyShift ? 4 : 1;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) nudge(-step, 0);
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) nudge(step, 0);
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) nudge(0, -step);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) nudge(0, step);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) mBrush = std::max(1, mBrush - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) mBrush = std::min(8, mBrush + 1);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete)) clearSelection();
    if (ImGui::IsKeyPressed(ImGuiKey_Enter)) commitFloat();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        if (mFloating) {
            mFloating = false;
            undo(); // the paste took an undo step
        } else mHasSel = false;
    }
}

void Painter::toolPanel(std::function<void()> const& save, std::function<void()> const& openExternal, int parts) {
    auto& t = T();
    if (!mImage) {
        ore::textWrapped(t.noPainting, ore::color::TextDim);
        return;
    }
    if (parts & PartHeader) {
    fonts::note(mName);
    ore::text(mName.c_str(), ore::color::Text, fonts::bold());
    ore::text(std::format("{}x{}  {}", mImage->width, mImage->height, mDirty ? t.unsaved : "").c_str(), mDirty ? ore::color::Yellow : ore::color::TextDim);
    { // three in a row when they fit, else they wrap
        float const w3 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        float const bw = std::max(w3, ImGui::CalcTextSize(t.save).x + ore::s(20));
        bool const  row = w3 >= ImGui::CalcTextSize(t.save).x + ore::s(20);
        if (ore::button("##save", t.save, ore::Variant::Primary, {bw, 0}, !mDirty)) save();
        if (row) ImGui::SameLine();
        if (ore::button("##undo", t.undo, ore::Variant::Dark, {bw, 0}, mUndo.empty())) undo();
        if (row) ImGui::SameLine();
        if (ore::button("##redo", t.redo, ore::Variant::Dark, {bw, 0}, mRedo.empty())) redo();
    }
    ImGui::Spacing();
    }

    // Tools.
    if (parts & PartTools) {
    struct Item {
        Tool        tool;
        char const* label;
        char const* key;
    } const tools[] = {{Tool::Pencil, t.toolPencil, "B"}, {Tool::Eraser, t.toolEraser, "E"}, {Tool::Fill, t.toolFill, "G"},
                       {Tool::Picker, t.toolPicker, "I"}, {Tool::Select, t.toolSelect, "M"}, {Tool::Move, t.toolMove, "V"}};
    // As many in a row as fit (2 to 6).
    int const   cols = std::clamp(int(ImGui::GetContentRegionAvail().x / ore::s(88)), 2, 6);
    float const w    = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * float(cols - 1)) / float(cols);
    for (size_t i = 0; i < 6; ++i) {
        if (i % size_t(cols)) ImGui::SameLine();
        std::string const id = std::format("##tool{}", i);
        if (ore::button(id.c_str(), tools[i].label, mTool == tools[i].tool ? ore::Variant::Primary : ore::Variant::Dark, {w, 0})) mTool = tools[i].tool;
        if (ImGui::IsItemHovered()) ore::tooltip(std::format("{} ({})", tools[i].label, tools[i].key).c_str());
    }
    if (mTool == Tool::Move) hintMark(t.moveHint, false, "uv");
    ImGui::SetNextItemWidth(std::min(ore::s(140), ImGui::GetContentRegionAvail().x * 0.45f));
    ImGui::SliderInt(t.brushSize, &mBrush, 1, 8);
    if (ImGui::GetContentRegionAvail().x > ImGui::CalcTextSize(t.mirror).x + ore::s(60)) ImGui::SameLine();
    ImGui::Checkbox(t.mirror, &mMirror);
    }

    // Colours: the picker with its values on the left; kept, recent and the picture's own colours beside it.
    if (parts & PartColors) {
    ImGui::Spacing();
    float const avail  = ImGui::GetContentRegionAvail().x;
    float const pickW  = std::clamp(avail * 0.42f, ore::s(200), ore::s(300));
    bool const  beside = avail > pickW + ore::s(220); // wide: the swatches go beside the picker
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(pickW);
    ImGui::ColorPicker4("##color", mColor,
                        ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoInputs);
    // The same colour as numbers: HEX, RGB (0-255, with alpha), HSV.
    float const labelW = ore::s(42);
    auto row = [&](char const* label, char const* id, ImGuiColorEditFlags flags) {
        ImGui::AlignTextToFramePadding();
        ore::text(label, ore::color::TextDim);
        ImGui::SameLine(labelW);
        ImGui::SetNextItemWidth(pickW - labelW);
        ImGui::ColorEdit4(id, mColor, flags | ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_NoLabel |
                                          ImGuiColorEditFlags_NoOptions | ImGuiColorEditFlags_AlphaPreview);
    };
    // (A field of our own: ImGui's reads "zz" as black. What is no colour leaves the colour as it was.)
    ImGui::AlignTextToFramePadding();
    ore::text("HEX", ore::color::TextDim);
    ImGui::SameLine(labelW);
    ImGui::SetNextItemWidth(pickW - labelW);
    ImGui::InputText("##hex", mHex, sizeof(mHex));
    if (ImGui::IsItemEdited() || ImGui::IsItemDeactivatedAfterEdit())
        if (auto const c = colorOfHex(mHex, ImGui::IsItemDeactivatedAfterEdit())) setColor(*c);
    if (!ImGui::IsItemActive()) {
        uint32_t const c = pack(mColor);
        std::snprintf(mHex, sizeof(mHex), "#%02X%02X%02X%02X", c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24);
    }
    row("RGB", "##rgb", ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_Uint8);
    row("HSV", "##hsv", ImGuiColorEditFlags_DisplayHSV | ImGuiColorEditFlags_NoAlpha);
    for (float& c : mColor) c = std::clamp(c, 0.f, 1.f); // (a typed 300 stays 255)
    ImGui::EndGroup();
    if (beside) ImGui::SameLine(0, ore::s(16));
    ImGui::BeginGroup();
    float const listW = beside ? ImGui::GetContentRegionAvail().x : avail;
    // removable: right-click takes a colour out (the kept ones).
    auto swatchRow = [&](std::vector<uint32_t> const& colors, char const* id, bool removable) {
        float const sz = ore::s(22), gap = ore::s(3);
        float       x  = 0;
        int         drop = -1;
        for (size_t i = 0; i < colors.size(); ++i) {
            if (x > 0 && x + sz > listW) x = 0;
            else if (i) ImGui::SameLine(0, gap);
            x += sz + gap;
            ImGui::PushID(id);
            ImGui::PushID(int(i));
            ImVec4 const c = ImGui::ColorConvertU32ToFloat4(toIm(colors[i]));
            if (ImGui::ColorButton("##sw", c, ImGuiColorEditFlags_AlphaPreview, {sz, sz})) setColor(colors[i]);
            if (removable && ImGui::IsItemClicked(ImGuiMouseButton_Right)) drop = int(i);
            ImGui::PopID();
            ImGui::PopID();
        }
        return drop;
    };
    // Kept colours.
    ImGui::AlignTextToFramePadding();
    ore::text(t.swatches, ore::color::TextDim);
    ImGui::SameLine();
    uint32_t const now = pack(mColor);
    bool const     kept = std::find(swatches.begin(), swatches.end(), now) != swatches.end();
    if (ImGui::SmallButton(t.swatchAdd) && !kept) {
        swatches.push_back(now);
        if (onSwatches) onSwatches();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", t.swatchTip);
    if (swatches.empty()) ore::text(t.swatchNone, ore::color::TextDim);
    else if (int const drop = swatchRow(swatches, "kept", true); drop >= 0) {
        swatches.erase(swatches.begin() + drop);
        if (onSwatches) onSwatches();
    }
    ImGui::Spacing();
    ore::text(t.recentColors, ore::color::TextDim);
    if (mRecent.empty()) ore::text(t.recentNone, ore::color::TextDim);
    else swatchRow(mRecent, "recent", false);
    ImGui::Spacing();
    // The picture's own colours, most used first.
    std::map<uint32_t, int> count;
    for (uint32_t c : mImage->pixels)
        if ((c >> 24) != 0) ++count[c];
    std::vector<std::pair<int, uint32_t>> order;
    for (auto const& [c, n] : count) order.push_back({-n, c});
    std::sort(order.begin(), order.end());
    std::vector<uint32_t> used;
    for (size_t i = 0; i < order.size() && i < 64; ++i) used.push_back(order[i].second);
    ore::text(tr(t.paletteN, count.size()).c_str(), ore::color::TextDim);
    swatchRow(used, "used", false);
    ImGui::EndGroup();
    }

    // Actions.
    if (parts & PartActions) {
    ImGui::Spacing();
    ore::text(mHasSel || mFloating ? t.onSelection : t.onPicture, ore::color::TextDim);
    // Buttons wrap to the panel's width.
    bool first = true;
    auto btn   = [&](char const* id, char const* label) {
        float const w = ImGui::CalcTextSize(label).x + ore::s(34);
        if (!first && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w <= ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
            ImGui::SameLine();
        first = false;
        return ore::button(id, label, ore::Variant::Dark);
    };
    if (btn("##flipH", t.flipH)) flip(true);
    if (btn("##flipV", t.flipV)) flip(false);
    if (btn("##rot", t.rotate)) rotate();
    if (btn("##copy", t.copy)) copy(false);
    if (btn("##cut", t.cut)) copy(true);
    if (btn("##paste", t.paste)) paste();
    if (btn("##all", t.selectAll)) selectAll();
    ImGui::Spacing();
    if (ore::button("##ext", t.openExternal, ore::Variant::Dark)) openExternal();
    }
    if (parts & PartKeys) {
        ImGui::Spacing();
        ore::text(t.keysTitle, ore::color::TextDim);
        hintMark(t.paintKeys, true, "keys");
    }
}

int Painter::frameTime() const { return animated() ? std::max(1, valueOr(mMeta["animation"], "frametime", 1)) : 1; }

std::vector<std::pair<int, int>> Painter::sequence() const {
    std::vector<std::pair<int, int>> seq;
    int const                        ft = frameTime(), n = frameCount();
    if (animated() && mMeta["animation"].contains("frames") && mMeta["animation"]["frames"].is_array()) {
        for (auto const& e : mMeta["animation"]["frames"]) {
            if (e.is_number_integer()) seq.push_back({e.get<int>(), ft});
            else if (e.is_object() && e.contains("index")) seq.push_back({valueOr(e, "index", 0), std::max(1, valueOr(e, "time", ft))});
        }
        std::erase_if(seq, [&](auto const& f) { return f.first < 0 || f.first >= n; });
    }
    if (seq.empty())
        for (int i = 0; i < n; ++i) seq.push_back({i, ft});
    return seq;
}

// Written as the plain list (or none at all) when it is just every frame in order at the usual time.
void Painter::setSequence(std::vector<std::pair<int, int>> const& seq) {
    if (!animated()) return;
    Json&     a     = mMeta["animation"];
    int const ft    = frameTime();
    bool      plain = int(seq.size()) == frameCount();
    for (size_t i = 0; plain && i < seq.size(); ++i) plain = seq[i].first == int(i) && seq[i].second == ft;
    if (plain) a.erase("frames");
    else {
        Json list = Json::array();
        for (auto const& [index, time] : seq) list.push_back(time == ft ? Json(index) : Json{{"index", index}, {"time", time}});
        a["frames"] = list;
    }
    mMetaTouched = true;
}

void Painter::makeAnimated() {
    if (!mImage || animated() || mImage->width != frameHeight()) return;
    commitFloat();
    pushUndo();
    if (!mMeta.is_object()) mMeta = Json::object();
    mMeta["animation"] = {{"frametime", 4}};
    mMetaTouched       = true;
    if (frameCount() == 1) { // a second frame, the same as the first
        int const fh = frameHeight();
        mImage->pixels.insert(mImage->pixels.end(), mImage->pixels.begin(), mImage->pixels.begin() + std::ptrdiff_t(size_t(fh) * size_t(mImage->width)));
        mImage->height += fh;
        mFrame = 1;
    }
    mChanged = mDirty = true;
}

void Painter::addFrame(bool copy) {
    if (!mImage || !animated()) return;
    commitFloat();
    pushUndo();
    auto              seq = sequence();
    int const         fh = frameHeight(), w = mImage->width, at = mFrame + 1;
    size_t const      row = size_t(fh) * size_t(w);
    std::vector<uint32_t> add(row, 0);
    if (copy) std::copy_n(mImage->pixels.begin() + std::ptrdiff_t(size_t(mFrame) * row), row, add.begin());
    mImage->pixels.insert(mImage->pixels.begin() + std::ptrdiff_t(size_t(at) * row), add.begin(), add.end());
    mImage->height += fh;
    // In the order: right after the frame it was added at.
    std::vector<std::pair<int, int>> out;
    bool                             placed = false;
    for (auto [i, t] : seq) {
        out.push_back({i >= at ? i + 1 : i, t});
        if (i == mFrame && !placed) out.push_back({at, t}), placed = true;
    }
    if (!placed) out.push_back({at, frameTime()});
    mFrame = at;
    setSequence(out);
    mChanged = mDirty = true;
}

void Painter::deleteFrame() {
    if (!mImage || !animated() || frameCount() <= 1) return;
    commitFloat();
    pushUndo();
    auto         seq = sequence();
    size_t const row = size_t(frameHeight()) * size_t(mImage->width);
    mImage->pixels.erase(mImage->pixels.begin() + std::ptrdiff_t(size_t(mFrame) * row), mImage->pixels.begin() + std::ptrdiff_t(size_t(mFrame + 1) * row));
    mImage->height -= frameHeight();
    std::vector<std::pair<int, int>> out;
    for (auto [i, t] : seq)
        if (i != mFrame) out.push_back({i > mFrame ? i - 1 : i, t});
    mFrame = std::min(mFrame, frameCount() - 1);
    setSequence(out);
    mChanged = mDirty = true;
}

void Painter::moveFrame(int by) {
    int const to = mFrame + by;
    if (!mImage || !animated() || to < 0 || to >= frameCount()) return;
    commitFloat();
    pushUndo();
    auto         seq = sequence();
    size_t const row = size_t(frameHeight()) * size_t(mImage->width);
    std::swap_ranges(mImage->pixels.begin() + std::ptrdiff_t(size_t(mFrame) * row), mImage->pixels.begin() + std::ptrdiff_t(size_t(mFrame + 1) * row),
                     mImage->pixels.begin() + std::ptrdiff_t(size_t(to) * row));
    // Each entry keeps its picture (and time), and the two trade places in the order.
    for (auto& [i, t] : seq) i = i == mFrame ? to : i == to ? mFrame : i;
    int a = -1, b = -1;
    for (int k = 0; k < int(seq.size()); ++k) {
        if (seq[size_t(k)].first == to && a < 0) a = k;
        if (seq[size_t(k)].first == mFrame && b < 0) b = k;
    }
    if (a >= 0 && b >= 0) std::swap(seq[size_t(a)], seq[size_t(b)]);
    mFrame = to;
    setSequence(seq);
    mChanged = mDirty = true;
}

void Painter::showFrame(int f) {
    if (!mImage) return;
    commitFloat();
    mHasSel  = false;
    mFrame   = std::clamp(f, 0, frameCount() - 1);
    mPlaying = false;
    mFrameScroll = true;
}

int Painter::playingFrame(float* blend, int* next) const {
    auto const seq = sequence();
    if (blend) *blend = 0;
    if (next) *next = -1;
    if (seq.empty()) return mFrame;
    int total = 0;
    for (auto const& f : seq) total += f.second;
    double const ticks = std::fmod((ImGui::GetTime() - mPlayStart) * 20.0, double(std::max(1, total)));
    double       at    = 0;
    for (size_t k = 0; k < seq.size(); ++k) {
        if (ticks < at + seq[k].second) {
            if (animated() && valueOr(mMeta["animation"], "interpolate", false) && blend && next) {
                *blend = float((ticks - at) / double(seq[k].second));
                *next  = seq[(k + 1) % seq.size()].first;
            }
            return seq[k].first;
        }
        at += seq[k].second;
    }
    return seq.back().first;
}

void Painter::framesPanel(Preview3D& preview, bool wide) {
    auto& t = T();
    if (!mImage) return;
    ImGui::AlignTextToFramePadding();
    ore::text(t.animTitle, ore::color::Text, fonts::bold());
    if (!animated()) {
        bool const square = mImage->width == frameHeight();
        bool const bedrock = mName.starts_with("bedrock:"); // the game reads no .mcmeta beside its own pictures
        ore::textWrapped(bedrock ? t.animBedrock : square ? t.animNone : t.animNotSquare, ore::color::TextDim);
        if (square && !bedrock && ore::button("##mkanim", t.animMake, ore::Variant::Primary)) makeAnimated();
        return;
    }
    int const n  = frameCount();
    auto      seq = sequence();
    // What can be done with the shown frame.
    if (wide) ImGui::SameLine(0, ore::s(12));
    if (ore::button("##play", mPlaying ? t.animPause : t.animPlay, mPlaying ? ore::Variant::Primary : ore::Variant::Dark)) {
        commitFloat();
        mPlaying = !mPlaying;
        mPlayStart = ImGui::GetTime();
    }
    ImGui::SameLine();
    if (ore::button("##addf", t.animAdd, ore::Variant::Dark)) addFrame(false);
    ImGui::SameLine();
    if (ore::button("##dupf", t.animCopy, ore::Variant::Dark)) addFrame(true);
    if (!wide) ImGui::Spacing();
    else ImGui::SameLine();
    if (ore::button("##left", t.animEarlier, ore::Variant::Dark, {0, 0}, mFrame == 0)) moveFrame(-1);
    ImGui::SameLine();
    if (ore::button("##right", t.animLater, ore::Variant::Dark, {0, 0}, mFrame + 1 >= n)) moveFrame(1);
    ImGui::SameLine();
    if (ore::button("##delf", t.animDelete, ore::Variant::Dark, {0, 0}, n <= 1)) deleteFrame();
    // Timing.
    ImGui::AlignTextToFramePadding();
    ore::text(t.animFrameTime, ore::color::TextDim);
    ImGui::SameLine();
    int ft = frameTime();
    ImGui::SetNextItemWidth(ore::s(140));
    if (ImGui::InputInt("##ft", &ft, 1, 5) && ft >= 1) {
        pushUndo();
        // Frames that had the usual time keep having it.
        auto s2 = sequence();
        for (auto& f : s2)
            if (f.second == frameTime()) f.second = ft;
        mMeta["animation"]["frametime"] = ft;
        setSequence(s2);
        mDirty = true;
    }
    if (ImGui::IsItemHovered()) ore::tooltip(t.animTicks);
    ImGui::SameLine();
    int mine = frameTime();
    for (auto const& f : seq)
        if (f.first == mFrame) {
            mine = f.second;
            break;
        }
    ImGui::AlignTextToFramePadding();
    ore::text(tr(t.animThisFrame, mFrame + 1).c_str(), ore::color::TextDim);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ore::s(140));
    if (ImGui::InputInt("##mine", &mine, 1, 5) && mine >= 1) {
        pushUndo();
        for (auto& f : seq)
            if (f.first == mFrame) f.second = mine;
        setSequence(seq);
        mDirty = true;
    }
    if (wide) ImGui::SameLine(0, ore::s(16));
    bool interp = valueOr(mMeta["animation"], "interpolate", false);
    if (ImGui::Checkbox(t.animInterpolate, &interp)) {
        pushUndo();
        if (interp) mMeta["animation"]["interpolate"] = true;
        else mMeta["animation"].erase("interpolate");
        mMetaTouched = mDirty = true;
    }
    if (ImGui::IsItemHovered()) ore::tooltip(t.animInterpolateTip);
    ImGui::SameLine();
    ImGui::Checkbox(t.animOnion, &mOnion);
    if (ImGui::IsItemHovered()) ore::tooltip(t.animOnionTip);
    // The frames, each a picture to click.
    float const sz = ore::s(wide ? 46 : 44), gap = ore::s(6);
    float       x  = 0;
    ImGui::Spacing();
    if (wide) ImGui::BeginChild("##strip", {0, sz + ImGui::GetTextLineHeight() + ore::s(18)}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    float const avail = wide ? 1e9f : ImGui::GetContentRegionAvail().x;
    int const   playing = mPlaying ? playingFrame(nullptr, nullptr) : -1;
    for (int f = 0; f < n; ++f) {
        if (f && x + sz <= avail) ImGui::SameLine(0, gap);
        else if (f) x = 0;
        x += sz + gap;
        ImGui::PushID(f);
        ImVec2 const at = ImGui::GetCursorScreenPos();
        auto*        dl = ImGui::GetWindowDrawList();
        if (ImGui::InvisibleButton("##fr", {sz, sz + ImGui::GetTextLineHeight()})) showFrame(f);
        bool const hov = ImGui::IsItemHovered();
        ImGui::PopID();
        dl->AddRectFilled(at, {at.x + sz, at.y + sz}, IM_COL32(58, 58, 62, 255));
        float const fv = 1.f / float(n);
        Preview3D::pixelArt(dl, true);
        dl->AddImage(preview.texture(mImage), at, {at.x + sz, at.y + sz}, {0, fv * float(f)}, {1, fv * float(f + 1)});
        Preview3D::pixelArt(dl, false);
        ImU32 const edge = f == mFrame ? ore::color::GreenEdge : f == playing ? ore::color::Yellow : hov ? ore::color::Gray : ore::color::Outline;
        dl->AddRect({at.x - 1, at.y - 1}, {at.x + sz + 1, at.y + sz + 1}, edge, 0, 0, f == mFrame || f == playing ? 3.f : 1.f);
        std::string const label = std::to_string(f + 1);
        ImVec2 const      ls    = ImGui::CalcTextSize(label.c_str());
        dl->AddText({at.x + (sz - ls.x) / 2, at.y + sz + 1}, f == mFrame ? ore::color::Text : ore::color::TextDim, label.c_str());
        if (wide && f == mFrame && mFrameScroll) ImGui::SetScrollHereX(0.5f), mFrameScroll = false;
    }
    if (wide) ImGui::EndChild();
}

void Painter::canvas(ImVec2 size, Preview3D& preview) {
    auto& t = T();
    if (!mImage || mImage->empty()) {
        ImGui::Dummy(size);
        return;
    }
    ImGuiIO&     io     = ImGui::GetIO();
    ImVec2 const origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    bool const hovered = ImGui::IsItemHovered();
    auto*      dl      = ImGui::GetWindowDrawList();
    dl->PushClipRect(origin, {origin.x + size.x, origin.y + size.y}, true);
    dl->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, ore::color::Inset);

    int const   iw = mImage->width, ih = frameHeight();
    float const fit = std::max(1.f, std::floor(std::min((size.x - 24) / float(iw), (size.y - 24) / float(ih))));
    if (mZoom <= 0 || mAutoFit) mZoom = fit, mPan = {0, 0};
    if (mAreaFit) { // a new face picked: its part fills the canvas
        mAreaFit         = false;
        mAutoFit         = false;
        auto const& a    = *mArea;
        float const aw   = std::max(1.f, a[2] - a[0]), ah = std::max(1.f, a[3] - a[1]);
        mZoom            = std::clamp(std::floor(std::min((size.x - 48) / aw, (size.y - 48) / ah)), 1.f, 96.f);
        mPan             = {(float(iw) / 2 - (a[0] + a[2]) / 2) * mZoom, (float(ih) / 2 - (a[1] + a[3]) / 2) * mZoom};
    }
    if (hovered && io.MouseWheel != 0) {
        mAutoFit        = false;
        float const old = mZoom;
        // Whole steps only, so every pixel of the picture is the same number of screen pixels.
        mZoom = std::clamp(io.MouseWheel > 0 ? std::max(old + 1, std::round(old * 1.25f)) : std::min(old - 1, std::round(old / 1.25f)), 1.f, 96.f);
        // Keep the pixel under the mouse in place.
        ImVec2 const c{origin.x + size.x / 2 + mPan.x, origin.y + size.y / 2 + mPan.y};
        mPan.x += (io.MousePos.x - c.x) * (1 - mZoom / old);
        mPan.y += (io.MousePos.y - c.y) * (1 - mZoom / old);
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0)) mAutoFit = false, mPan.x += io.MouseDelta.x, mPan.y += io.MouseDelta.y;
    ImVec2 const p0{std::floor(origin.x + size.x / 2 + mPan.x - float(iw) * mZoom / 2), std::floor(origin.y + size.y / 2 + mPan.y - float(ih) * mZoom / 2)};
    ImVec2 const p1{p0.x + float(iw) * mZoom, p0.y + float(ih) * mZoom};
    if (ImGui::BeginDragDropTarget()) { // a picture from the textures list
        if (ImGuiPayload const* pl = ImGui::AcceptDragDropPayload("TS_TEX"))
            mDrop = Drop{std::string(static_cast<char const*>(pl->Data)), int(std::floor((io.MousePos.x - p0.x) / mZoom)), int(std::floor((io.MousePos.y - p0.y) / mZoom))};
        ImGui::EndDragDropTarget();
    }

    // Checks behind, so see-through pixels show.
    float const cs = mZoom >= 4 ? mZoom : 4.f; // one check per pixel, so the checks show the pixels
    for (float y = p0.y; y < p1.y; y += cs)
        for (float x = p0.x; x < p1.x; x += cs)
            if ((int((x - p0.x) / cs) + int((y - p0.y) / cs)) % 2)
                dl->AddRectFilled({x, y}, {std::min(x + cs, p1.x), std::min(y + cs, p1.y)}, IM_COL32(70, 70, 74, 255));
            else dl->AddRectFilled({x, y}, {std::min(x + cs, p1.x), std::min(y + cs, p1.y)}, IM_COL32(52, 52, 56, 255));
    Preview3D::pixelArt(dl, true);
    auto layerFrame = [](java::Image const* img) { // a layer's first frame (layers do not move)
        float const v = img->height > img->width && img->height % img->width == 0 ? float(img->width) / float(img->height) : 1.f;
        return ImVec2{1, v};
    };
    for (auto const* img : mBelow)
        if (img && !img->empty()) dl->AddImage(preview.texture(img), p0, p1, {0, 0}, layerFrame(img));
    {
        int const   n = frameCount();
        float       blend = 0;
        int         next  = -1;
        int const   shown = mPlaying ? playingFrame(&blend, &next) : mFrame;
        float const fv    = 1.f / float(n);
        if (mPlaying && next >= 0 && blend > 0) { // interpolated: the two frames mixed
            mBlend.width = iw, mBlend.height = ih;
            mBlend.pixels.resize(size_t(iw) * size_t(ih));
            for (int y = 0; y < ih; ++y)
                for (int x = 0; x < iw; ++x) {
                    uint32_t const a = mImage->at(x, y + shown * ih), b = mImage->at(x, y + next * ih);
                    uint32_t       c = 0;
                    for (int k = 0; k < 4; ++k) {
                        float const ca = float((a >> (8 * k)) & 0xFF), cb = float((b >> (8 * k)) & 0xFF);
                        c |= uint32_t(ca + (cb - ca) * blend + 0.5f) << (8 * k);
                    }
                    mBlend.pixels[size_t(y) * size_t(iw) + size_t(x)] = c;
                }
            preview.refresh(&mBlend);
            dl->AddImage(preview.texture(&mBlend), p0, p1);
        } else dl->AddImage(preview.texture(mImage), p0, p1, {0, fv * float(shown)}, {1, fv * float(shown + 1)});
        for (auto const* img : mAbove)
            if (img && !img->empty()) dl->AddImage(preview.texture(img), p0, p1, {0, 0}, layerFrame(img), IM_COL32(255, 255, 255, 110));
        if (mOnion && !mPlaying && n > 1) { // the frames before and after, faint
            if (mFrame > 0) dl->AddImage(preview.texture(mImage), p0, p1, {0, fv * float(mFrame - 1)}, {1, fv * float(mFrame)}, IM_COL32(255, 140, 140, 70));
            if (mFrame + 1 < n) dl->AddImage(preview.texture(mImage), p0, p1, {0, fv * float(mFrame + 1)}, {1, fv * float(mFrame + 2)}, IM_COL32(140, 190, 255, 60));
        }
    }
    if (mFloating) {
        ImVec2 const f0{p0.x + float(mFloatX) * mZoom, p0.y + float(mFloatY) * mZoom};
        dl->AddImage(preview.texture(&mFloat), f0, {f0.x + float(mFloat.width) * mZoom, f0.y + float(mFloat.height) * mZoom});
        dl->AddRect(f0, {f0.x + float(mFloat.width) * mZoom, f0.y + float(mFloat.height) * mZoom}, ore::color::Yellow, 0, 0, 2);
    }
    Preview3D::pixelArt(dl, false);
    if (mGrid && mZoom >= 6) {
        for (int x = 0; x <= iw; ++x) dl->AddLine({p0.x + float(x) * mZoom, p0.y}, {p0.x + float(x) * mZoom, p1.y}, IM_COL32(0, 0, 0, x % 16 ? 40 : 110));
        for (int y = 0; y <= ih; ++y) dl->AddLine({p0.x, p0.y + float(y) * mZoom}, {p1.x, p0.y + float(y) * mZoom}, IM_COL32(0, 0, 0, y % 16 ? 40 : 110));
    }
    dl->AddRect({p0.x - 1, p0.y - 1}, {p1.x + 1, p1.y + 1}, ore::color::Outline, 0, 0, 2);
    if (mArea) { // the picked face's part: the rest dimmed
        auto a = *mArea;
        if (mAreaDrag || mAreaHeld) {
            dl->AddRect({p0.x + a[0] * mZoom, p0.y + a[1] * mZoom}, {p0.x + a[2] * mZoom, p0.y + a[3] * mZoom}, IM_COL32(255, 220, 80, 110), 0, 0, 1.5f);
            a[0] += float(mAreaDX), a[2] += float(mAreaDX), a[1] += float(mAreaDY), a[3] += float(mAreaDY);
        }
        ImVec2 const a0{p0.x + a[0] * mZoom, p0.y + a[1] * mZoom}, a1{p0.x + a[2] * mZoom, p0.y + a[3] * mZoom};
        ImU32 const  dim = IM_COL32(0, 0, 0, 120);
        dl->AddRectFilled(p0, {p1.x, a0.y}, dim);
        dl->AddRectFilled({p0.x, a1.y}, p1, dim);
        dl->AddRectFilled({p0.x, a0.y}, {a0.x, a1.y}, dim);
        dl->AddRectFilled({a1.x, a0.y}, {p1.x, a1.y}, dim);
        dl->AddRect(a0, a1, ore::color::Yellow, 0, 0, 2.5f);
    }
    if (mHasSel && !mFloating)
        dl->AddRect({p0.x + float(mSelX0) * mZoom, p0.y + float(mSelY0) * mZoom}, {p0.x + float(mSelX1 + 1) * mZoom, p0.y + float(mSelY1 + 1) * mZoom},
                    IM_COL32(255, 255, 255, 230), 0, 0, 1.5f);

    // The pixel under the mouse.
    int const mx = int(std::floor((io.MousePos.x - p0.x) / mZoom)), my = int(std::floor((io.MousePos.y - p0.y) / mZoom));
    bool const inside = mx >= 0 && my >= 0 && mx < iw && my < ih;
    bool const onFloat = mFloating && mx >= mFloatX && my >= mFloatY && mx < mFloatX + mFloat.width && my < mFloatY + mFloat.height;
    bool const onSel   = !mFloating && mHasSel && mx >= mSelX0 && mx <= mSelX1 && my >= mSelY0 && my <= mSelY1;
    bool const onArea  = mArea && float(mx) >= (*mArea)[0] && float(my) >= (*mArea)[1] && float(mx) < (*mArea)[2] && float(my) < (*mArea)[3];
    if (hovered && (mTool == Tool::Select || mTool == Tool::Move) && (onFloat || onSel || (mTool == Tool::Move && onArea)))
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    if (hovered && inside && mTool != Tool::Select && mTool != Tool::Move) {
        int const r0 = -(mBrush - 1) / 2, r1 = mBrush / 2;
        ImU32 const c = mTool == Tool::Eraser ? IM_COL32(255, 255, 255, 160) : (pack(mColor) | 0xFF000000u);
        dl->AddRect({p0.x + float(mx + r0) * mZoom, p0.y + float(my + r0) * mZoom}, {p0.x + float(mx + r1 + 1) * mZoom, p0.y + float(my + r1 + 1) * mZoom}, c, 0, 0, 2);
    }
    dl->PopClipRect();

    // The "(?)" in the corner: a click on it opens the manual and must not paint what lies under it.
    ImVec2 const hintSize = ImGui::CalcTextSize("(?)");
    ImVec2 const hintAt{origin.x + 8, origin.y + size.y - hintSize.y - 6};
    bool const   onHint = hovered && io.MousePos.x >= hintAt.x && io.MousePos.x <= hintAt.x + hintSize.x && io.MousePos.y >= hintAt.y && io.MousePos.y <= hintAt.y + hintSize.y;
    // Tools.
    bool const left = !onHint && ImGui::IsMouseClicked(ImGuiMouseButton_Left), right = !onHint && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    if (mTool == Tool::Move) {
        if (hovered && left) {
            if (onSel) lift();
            if (onFloat || onSel) {
                mDragFloat = true;
                mDragDX = mx - mFloatX, mDragDY = my - mFloatY;
            } else if (onArea) {
                mAreaDrag = true;
                mAreaSX = mx, mAreaSY = my, mAreaDX = mAreaDY = 0;
            }
        }
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (mDragFloat) {
                mDirty |= mFloatX != mx - mDragDX || mFloatY != my - mDragDY;
                mFloatX = mx - mDragDX, mFloatY = my - mDragDY;
                mChanged = true;
            } else if (mAreaDrag && mArea) { // whole pixels, kept on the picture
                auto const& a = *mArea;
                mAreaDX = std::clamp(mx - mAreaSX, int(-a[0]), int(float(iw) - a[2]));
                mAreaDY = std::clamp(my - mAreaSY, int(-a[1]), int(float(ih) - a[3]));
            }
        } else {
            if (mAreaDrag && (mAreaDX || mAreaDY)) mAreaMoved = std::array<int, 2>{mAreaDX, mAreaDY}, mAreaHeld = true;
            else if (mAreaDrag) mAreaDX = mAreaDY = 0;
            mDragFloat = mAreaDrag = false;
        }
    } else if (mTool == Tool::Select) {
        if (hovered && left) {
            if (onSel) lift(); // dragging inside the selection moves its pixels
            if (onFloat || onSel) {
                mDragFloat = true;
                mDragDX = mx - mFloatX, mDragDY = my - mFloatY;
            } else {
                commitFloat();
                mSelecting = true;
                mHasSel    = true;
                mSelX0 = mSelX1 = std::clamp(mx, 0, iw - 1);
                mSelY0 = mSelY1 = std::clamp(my, 0, ih - 1);
            }
        }
        static int ax = 0, ay = 0;
        if (hovered && left && mSelecting) ax = mSelX0, ay = mSelY0;
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (mDragFloat) {
                mDirty |= mFloatX != mx - mDragDX || mFloatY != my - mDragDY;
                mFloatX = mx - mDragDX, mFloatY = my - mDragDY;
                mChanged = true;
            } else if (mSelecting) {
                int const cx = std::clamp(mx, 0, iw - 1), cy = std::clamp(my, 0, ih - 1);
                mSelX0 = std::min(ax, cx), mSelX1 = std::max(ax, cx), mSelY0 = std::min(ay, cy), mSelY1 = std::max(ay, cy);
            }
        } else mDragFloat = mSelecting = false;
    } else {
        if (hovered && inside && (left || right)) {
            strokeBegin();
            strokeAt(mx, my, right);
        } else if (mStroking && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right))) {
            if (inside) strokeAt(mx, my, ImGui::IsMouseDown(ImGuiMouseButton_Right));
        } else if (mStroking) strokeEnd();
    }

    // Footer: where the mouse is and the zoom.
    std::string const info = inside ? std::format("{}, {}   {}%", mx, my, int(mZoom * 100)) : std::format("{}%", int(mZoom * 100));
    ImVec2 const      ts   = ImGui::CalcTextSize(info.c_str());
    dl->AddText({origin.x + size.x - ts.x - 8, origin.y + size.y - ts.y - 6}, ore::color::TextDim, info.c_str());
    { // the mouse buttons, behind a "(?)" in the corner
        dl->AddText(hintAt, ore::color::TextDim, "(?)");
        if (onHint) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) openManual("paint");
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(t.paintHint);
            ImGui::TextDisabled("%s", t.manualClick);
            ImGui::EndTooltip();
        }
    }
}

} // namespace tessera::studio
