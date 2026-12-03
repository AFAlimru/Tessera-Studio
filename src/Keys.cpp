#include "Keys.h"

#include "StudioText.h"

#include <cstring>

namespace tessera::studio {

namespace {

struct Info {
    char const* id;
    Chord       chord;
};

Info info(Action a) {
    using K = ImGuiKey;
    switch (a) {
    case Action::NewPack: return {"newPack", {K(ImGuiKey_N), true}};
    case Action::OpenFolder: return {"openFolder", {K(ImGuiKey_O), true}};
    case Action::ImportTextures: return {"importTextures", {K(ImGuiKey_I), true}};
    case Action::AddBlock: return {"addBlock", {K(ImGuiKey_B), true}};
    case Action::Export: return {"export", {K(ImGuiKey_E), true}};
    case Action::Reload: return {"reload", {K(ImGuiKey_F5)}};
    case Action::ResetView: return {"resetView", {K(ImGuiKey_Home)}};
    case Action::PanLeft: return {"panLeft", {K(ImGuiKey_LeftArrow)}};
    case Action::PanRight: return {"panRight", {K(ImGuiKey_RightArrow)}};
    case Action::PanUp: return {"panUp", {K(ImGuiKey_UpArrow)}};
    case Action::PanDown: return {"panDown", {K(ImGuiKey_DownArrow)}};
    case Action::ZoomIn: return {"zoomIn", {K(ImGuiKey_PageUp)}};
    case Action::ZoomOut: return {"zoomOut", {K(ImGuiKey_PageDown)}};
    case Action::NudgeXPlus: return {"nudgeX+", {K(ImGuiKey_RightArrow), false, false, true}};
    case Action::NudgeXMinus: return {"nudgeX-", {K(ImGuiKey_LeftArrow), false, false, true}};
    case Action::NudgeYPlus: return {"nudgeY+", {K(ImGuiKey_PageUp), false, false, true}};
    case Action::NudgeYMinus: return {"nudgeY-", {K(ImGuiKey_PageDown), false, false, true}};
    case Action::NudgeZPlus: return {"nudgeZ+", {K(ImGuiKey_DownArrow), false, false, true}};
    case Action::NudgeZMinus: return {"nudgeZ-", {K(ImGuiKey_UpArrow), false, false, true}};
    case Action::GizmoMove: return {"gizmoMove", {K(ImGuiKey_W)}};
    case Action::GizmoRotate: return {"gizmoRotate", {K(ImGuiKey_E)}};
    case Action::GizmoResize: return {"gizmoResize", {K(ImGuiKey_R)}};
    case Action::ToggleSpace: return {"toggleSpace", {K(ImGuiKey_X)}};
    case Action::ToolPick: return {"toolPick", {K(ImGuiKey_Q)}};
    case Action::ToolPaint: return {"toolPaint", {K(ImGuiKey_P)}};
    case Action::Back: return {"back", {K(ImGuiKey_Backspace)}};
    default: return {"?", {}};
    }
}

bool isModifier(ImGuiKey k) {
    return k == ImGuiKey_LeftCtrl || k == ImGuiKey_RightCtrl || k == ImGuiKey_LeftShift || k == ImGuiKey_RightShift || k == ImGuiKey_LeftAlt ||
           k == ImGuiKey_RightAlt || k == ImGuiKey_LeftSuper || k == ImGuiKey_RightSuper || k == ImGuiKey_ReservedForModCtrl ||
           k == ImGuiKey_ReservedForModShift || k == ImGuiKey_ReservedForModAlt || k == ImGuiKey_ReservedForModSuper;
}

bool modsMatch(Chord const& c) {
    ImGuiIO& io = ImGui::GetIO();
    return io.KeyCtrl == c.ctrl && io.KeyShift == c.shift && io.KeyAlt == c.alt;
}

} // namespace

char const* actionId(Action a) { return info(a).id; }
Chord       defaultChord(Action a) { return info(a).chord; }

char const* actionLabel(Action a) {
    auto& t = T();
    switch (a) {
    case Action::NewPack: return t.newPack;
    case Action::OpenFolder: return t.openFolder;
    case Action::ImportTextures: return t.actImport;
    case Action::AddBlock: return t.actAddBlock;
    case Action::Export: return t.exportPack;
    case Action::Reload: return t.reload;
    case Action::ResetView: return t.actResetView;
    case Action::PanLeft: return t.actPanLeft;
    case Action::PanRight: return t.actPanRight;
    case Action::PanUp: return t.actPanUp;
    case Action::PanDown: return t.actPanDown;
    case Action::ZoomIn: return t.actZoomIn;
    case Action::ZoomOut: return t.actZoomOut;
    case Action::NudgeXPlus: return t.actNudgeXp;
    case Action::NudgeXMinus: return t.actNudgeXm;
    case Action::NudgeYPlus: return t.actNudgeYp;
    case Action::NudgeYMinus: return t.actNudgeYm;
    case Action::NudgeZPlus: return t.actNudgeZp;
    case Action::NudgeZMinus: return t.actNudgeZm;
    case Action::GizmoMove: return t.gizmoMove;
    case Action::GizmoRotate: return t.gizmoRotate;
    case Action::GizmoResize: return t.gizmoResize;
    case Action::ToggleSpace: return t.actToggleSpace;
    case Action::ToolPick: return t.toolPick;
    case Action::ToolPaint: return t.toolPaint;
    case Action::Back: return t.back;
    default: return "?";
    }
}

std::string chordText(Chord const& c) {
    if (c.key == ImGuiKey_None) return "—";
    std::string s;
    if (c.ctrl) s += "Ctrl+";
    if (c.shift) s += "Shift+";
    if (c.alt) s += "Alt+";
    switch (c.key) {
    case ImGuiKey_LeftArrow: s += "←"; break;
    case ImGuiKey_RightArrow: s += "→"; break;
    case ImGuiKey_UpArrow: s += "↑"; break;
    case ImGuiKey_DownArrow: s += "↓"; break;
    default: s += ImGui::GetKeyName(c.key);
    }
    return s;
}

std::optional<Chord> parseChord(std::string const& text) {
    Chord       c;
    std::string rest = text;
    for (;;) {
        if (rest.starts_with("Ctrl+")) c.ctrl = true, rest = rest.substr(5);
        else if (rest.starts_with("Shift+")) c.shift = true, rest = rest.substr(6);
        else if (rest.starts_with("Alt+")) c.alt = true, rest = rest.substr(4);
        else break;
    }
    if (rest == "—" || rest.empty()) return c; // no key
    if (rest == "←") c.key = ImGuiKey_LeftArrow;
    else if (rest == "→") c.key = ImGuiKey_RightArrow;
    else if (rest == "↑") c.key = ImGuiKey_UpArrow;
    else if (rest == "↓") c.key = ImGuiKey_DownArrow;
    else
        for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
            if (rest == ImGui::GetKeyName(ImGuiKey(k))) {
                c.key = ImGuiKey(k);
                break;
            }
    if (c.key == ImGuiKey_None) return std::nullopt;
    return c;
}

Keymap::Keymap() { resetAll(); }

void Keymap::resetAll() {
    for (size_t i = 0; i < mChords.size(); ++i) mChords[i] = defaultChord(Action(i));
}

void Keymap::load(std::map<std::string, std::string> const& saved) {
    resetAll();
    for (size_t i = 0; i < mChords.size(); ++i)
        if (auto it = saved.find(actionId(Action(i))); it != saved.end())
            if (auto c = parseChord(it->second)) mChords[i] = *c;
}

std::map<std::string, std::string> Keymap::save() const {
    std::map<std::string, std::string> out;
    for (size_t i = 0; i < mChords.size(); ++i)
        if (!(mChords[i] == defaultChord(Action(i)))) out[actionId(Action(i))] = chordText(mChords[i]);
    return out;
}

bool Keymap::pressed(Action a, bool repeat) const {
    Chord const& c = get(a);
    return c.key != ImGuiKey_None && modsMatch(c) && ImGui::IsKeyPressed(c.key, repeat);
}

bool Keymap::down(Action a) const {
    Chord const& c = get(a);
    return c.key != ImGuiKey_None && modsMatch(c) && ImGui::IsKeyDown(c.key);
}

std::optional<Chord> captureChord(bool& cancelled) {
    cancelled = false;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        cancelled = true;
        return std::nullopt;
    }
    ImGuiIO& io = ImGui::GetIO();
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
        ImGuiKey const key = ImGuiKey(k);
        if (isModifier(key) || key == ImGuiKey_Escape || (key >= ImGuiKey_MouseLeft && key <= ImGuiKey_MouseWheelY)) continue;
        if (ImGui::IsKeyPressed(key, false)) return Chord{key, io.KeyCtrl, io.KeyShift, io.KeyAlt};
    }
    return std::nullopt;
}

} // namespace tessera::studio
