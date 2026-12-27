// Tessera Studio - the pixel painter: a 2D canvas for one texture, also painted through the 3D view.
#pragma once

#include "PackKit.h"

#include <imgui.h>

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tessera::studio {

class Preview3D;

class Painter {
public:
    enum class Tool { Pencil, Eraser, Fill, Picker, Select, Move };

    // The picture lives in the TextureStore; the painter changes it in place.
    void open(std::string const& name, java::Image* image);
    void close();
    // The same picture moved (the store was reloaded): keep the history.
    void rebind(java::Image* image) {
        mImage   = image;
        mChanged = true;
    }
    bool               isOpen() const { return mImage != nullptr; }
    std::string const& name() const { return mName; }
    java::Image*       image() const { return mImage; }
    bool               dirty() const { return mDirty; }
    void               markSaved() { mDirty = mMetaTouched = false; }

    // The picture's .mcmeta (null: none). Animated pictures are a column of square frames; the canvas
    // shows and paints one frame at a time.
    void        setMeta(Json meta) { mMeta = std::move(meta), mMetaTouched = false; }
    Json const& meta() const { return mMeta; }
    bool        metaTouched() const { return mMetaTouched; } // the .mcmeta must be written (or removed) on saving
    int         frameHeight() const;
    int         frameCount() const;
    int         frame() const { return mFrame; }
    bool        canUndo() const { return !mUndo.empty(); }
    bool        canRedo() const { return !mRedo.empty(); }
    int         shownFrame() const { return mPlaying ? playingFrame(nullptr, nullptr) : mFrame; }
    // The picture's other layers, drawn under it and (faint) over it on the canvas.
    void setStack(std::vector<java::Image const*> below, std::vector<java::Image const*> above) {
        mBelow = std::move(below), mAbove = std::move(above);
    }
    // The frames strip with its buttons, playback and onion skin.
    void framesPanel(Preview3D& preview, bool wide);

    // The right-panel part: tools, colours, palette, actions (or some of them: Part bits).
    enum Part { PartHeader = 1, PartTools = 2, PartColors = 4, PartActions = 8, PartKeys = 16, PartAll = 31 };
    void toolPanel(std::function<void()> const& save, std::function<void()> const& openExternal, int parts = PartAll);
    // The part of the picture one face shows (in pixels; none: no such part). The canvas zooms to it
    // when it changes and dims the rest.
    void setArea(std::optional<std::array<float, 4>> area);
    // Once after the face's part was dragged with the move tool: how far, in pixels.
    // A step done outside the picture (a face's area moved, a layer moved): Ctrl+Z here undoes it in its turn,
    // through onOther, which is given the step's number and answers false when that step is no longer there
    // (undone elsewhere, another model): the next one is taken then.
    void     pushOther(size_t step) {
        pushUndo();
        if (!mUndo.empty()) mUndo.back().other = step;
    }
    std::function<bool(bool redo, size_t step)> onOther;
    // Colours kept for the open pack (Studio stores them per pack); onSwatches after a change.
    std::vector<uint32_t> swatches;
    std::function<void()> onSwatches;
    // A picture dragged onto the canvas (its name and the pixel it was let go over), once.
    struct Drop {
        std::string name;
        int         x = 0, y = 0;
    };
    std::optional<Drop> takeDrop() { return std::exchange(mDrop, std::nullopt); }
    // Puts a picture on the canvas as a piece to move (centred on a pixel), as pasting does.
    void pasteImage(java::Image img, int cx, int cy);
    std::optional<std::array<int, 2>> takeAreaMove() {
        auto m = mAreaMoved;
        mAreaMoved.reset();
        return m;
    }
    // The canvas, filling `size`.
    void canvas(ImVec2 size, Preview3D& preview);
    // Keyboard shortcuts (when no text field has the keyboard).
    void shortcuts(std::function<void()> const& save);

    // Painting through the 3D view: a stroke of pixel positions on this picture.
    bool paintsWithPointer() const { return mTool != Tool::Select; }
    void strokeBegin();
    void strokeAt(int x, int y, bool rightButton);
    void strokeEnd();

    // True once after the picture (or the floating paste) changed: upload it again.
    bool takeChanged();
    java::Image const* floating() const { return mFloating ? &mFloat : nullptr; }
    // The picture as it looks: with the floating piece put down (a copy; the piece goes on floating).
    java::Image flattened() const;

    Tool  tool() const { return mTool; }
    void  setTool(Tool t) { mTool = t; }
    void  setColor(uint32_t rgba);
    uint32_t color() const;

private:
    void     pushUndo();
    void     undo();
    void     redo();
    void     put(int x, int y, uint32_t c);
    void     dab(int x, int y, uint32_t c);
    void     fill(int x, int y, uint32_t c);
    void     copy(bool cut);
    void     paste();
    void     commitFloat();
    void     stamp(java::Image& on) const; // the floating piece put down on a picture
    void     lift();                 // the selected pixels become a floating piece (the place left clear)
    void     nudge(int dx, int dy); // moves the selected pixels
    void     flip(bool horizontal);
    void     rotate();
    void     selectAll();
    void     clearSelection();
    void     rememberColor(uint32_t c);
    uint32_t& pix(int x, int y); // in the shown frame
    uint32_t  px(int x, int y) const;
    // Animation.
    bool                             animated() const { return mMeta.is_object() && mMeta.contains("animation") && mMeta["animation"].is_object(); }
    int                              frameTime() const;
    std::vector<std::pair<int, int>> sequence() const; // frame index, ticks
    void                             setSequence(std::vector<std::pair<int, int>> const& seq);
    void                             makeAnimated();
    void                             addFrame(bool copy);
    void                             deleteFrame();
    void                             moveFrame(int by);
    void                             showFrame(int f);
    int                              playingFrame(float* blend, int* next) const; // the frame playback is at
    uint32_t brushColor(bool rightButton) const;

    std::string  mName;
    java::Image* mImage = nullptr;
    bool         mDirty = false, mChanged = false;
    struct Snap {
        java::Image image;
        Json        meta;
        int         frame = 0;
        size_t      other = 0; // a step outside the picture (its number), else 0
    };
    std::vector<Snap> mUndo, mRedo;
    Json              mMeta;
    bool              mMetaTouched = false;
    int               mFrame       = 0;
    bool              mPlaying = false, mOnion = false;
    double            mPlayStart = 0;
    java::Image       mBlend; // an in-between frame while playing with interpolation
    std::vector<java::Image const*> mBelow, mAbove;

    Tool  mTool = Tool::Pencil;
    float mColor[4]{0.85f, 0.2f, 0.25f, 1.f};
    char                  mHex[16]   = "";   // the HEX field while it is typed in
    int   mBrush  = 1;
    bool  mMirror = false;
    std::vector<uint32_t> mRecent;

    // Stroke.
    bool mStroking = false;
    int  mLastX = -1, mLastY = -1;

    // Selection and the floating paste.
    bool        mHasSel = false;
    int         mSelX0 = 0, mSelY0 = 0, mSelX1 = 0, mSelY1 = 0; // inclusive
    std::optional<Drop> mDrop;
    bool        mFloating = false;
    java::Image mFloat;
    int         mFloatX = 0, mFloatY = 0;
    bool        mDragFloat = false;
    int         mDragDX = 0, mDragDY = 0;
    bool        mSelecting = false;

    std::optional<std::array<float, 4>> mArea; // x0 y0 x1 y1
    bool                                mAreaFit = false;
    // Dragging the face's part (its UV) with the move tool.
    bool                              mAreaDrag = false;
    int                               mAreaSX = 0, mAreaSY = 0, mAreaDX = 0, mAreaDY = 0;
    bool                              mAreaHeld = false; // the dragged place shown until the face has it
    std::optional<std::array<int, 2>> mAreaMoved;

    // View.
    float  mZoom = 0; // 0: fit
    bool   mAutoFit = true; // fits the canvas until zoomed or panned
    bool   mFrameScroll = false;
    ImVec2 mPan{0, 0};
    bool   mGrid = true;
};

} // namespace tessera::studio
