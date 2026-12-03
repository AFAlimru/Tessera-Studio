// Tessera Studio - long explanations kept off the panels: a small "(?)" that shows them on hover.
#pragma once

#include "Manual.h"
#include "StudioText.h"
#include "ui/Fonts.h"
#include "ui/OreTheme.h"

#include <imgui.h>

#include <algorithm>

namespace tessera::studio {

namespace ore   = tessera::ui::ore;
namespace fonts = tessera::ui::fonts;

// With `chapter`, a click opens that chapter of the manual.
inline void hintMark(char const* text, bool sameLine = true, char const* chapter = nullptr) {
    if (!text || !*text) return;
    if (sameLine) ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ore::color::TextDim));
    ImGui::TextUnformatted("(?)");
    ImGui::PopStyleColor();
    if (!ImGui::IsItemHovered()) return;
    if (chapter) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) openManual(chapter);
    }
    fonts::note(text);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ore::s(10), ore::s(8)});
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ore::s(380));
    ImGui::TextUnformatted(text);
    if (chapter) {
        fonts::note(T().manualClick);
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ore::color::TextDim));
        ImGui::TextUnformatted(T().manualClick);
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
    ImGui::PopStyleVar();
}

// Sections side by side when the panel is wide (one column per ~330 px, at most `most`), one under
// another otherwise: call next() between sections.
class SideBySide {
public:
    explicit SideBySide(char const* id, int most = 3, float minWidth = 0) {
        float const w  = ImGui::GetContentRegionAvail().x;
        int const   n  = std::clamp(int(w / (minWidth > 0 ? minWidth : ore::s(330))), 1, most);
        if (n > 1) mTable = ImGui::BeginTable(id, n, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_PadOuterX);
        if (mTable) ImGui::TableNextColumn();
    }
    void next() {
        if (mTable) ImGui::TableNextColumn();
        else ImGui::Separator();
    }
    ~SideBySide() {
        if (mTable) ImGui::EndTable();
    }
    SideBySide(SideBySide const&)            = delete;
    SideBySide& operator=(SideBySide const&) = delete;

private:
    bool mTable = false;
};

} // namespace tessera::studio
