// Tessera Studio - keyboard shortcuts the person can change (saved with the settings).
#pragma once

#include <imgui.h>

#include <array>
#include <map>
#include <optional>
#include <string>

namespace tessera::studio {

enum class Action {
    NewPack,
    OpenFolder,
    ImportTextures,
    AddBlock,
    Export,
    Reload,
    ResetView,
    PanLeft,
    PanRight,
    PanUp,
    PanDown,
    ZoomIn,
    ZoomOut,
    NudgeXPlus,
    NudgeXMinus,
    NudgeYPlus,
    NudgeYMinus,
    NudgeZPlus,
    NudgeZMinus,
    GizmoMove,
    GizmoRotate,
    GizmoResize,
    ToggleSpace,
    ToolPick,
    ToolPaint,
    Back,
    Count
};

struct Chord {
    ImGuiKey key   = ImGuiKey_None;
    bool     ctrl  = false;
    bool     shift = false;
    bool     alt   = false;
    bool     operator==(Chord const&) const = default;
};

char const*         actionId(Action a);    // stable name in the settings file
char const*         actionLabel(Action a); // in the person's language
Chord               defaultChord(Action a);
std::string         chordText(Chord const& c);
std::optional<Chord> parseChord(std::string const& text);

class Keymap {
public:
    Keymap();
    void load(std::map<std::string, std::string> const& saved);
    std::map<std::string, std::string> save() const;

    Chord const& get(Action a) const { return mChords[size_t(a)]; }
    void         set(Action a, Chord c) { mChords[size_t(a)] = c; }
    void         reset(Action a) { mChords[size_t(a)] = defaultChord(a); }
    void         resetAll();

    // Exactly these modifiers held (so Alt+Left is not also Left).
    bool pressed(Action a, bool repeat = false) const;
    bool down(Action a) const;

private:
    std::array<Chord, size_t(Action::Count)> mChords;
};

// For the settings: waits for the next key (with modifiers); Esc gives up.
std::optional<Chord> captureChord(bool& cancelled);

} // namespace tessera::studio
