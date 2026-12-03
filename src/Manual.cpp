#include "Manual.h"

#include "StudioText.h"

#include "ui/Fonts.h"
#include "ui/OreTheme.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace tessera::studio {

namespace ore   = tessera::ui::ore;
namespace fonts = tessera::ui::fonts;

namespace {

struct State {
    bool        open = false, focus = false, scrollTop = false, scrollToHit = false;
    std::string lastQuery;
    std::string chapter = "start";
    char        search[128]{};
};
State& state() {
    static State s;
    return s;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The text as shown: without the `code` and **bold** marks.
std::string plain(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '`') continue;
        if (s[i] == '*' && i + 1 < s.size() && s[i + 1] == '*') {
            ++i;
            continue;
        }
        out += s[i];
    }
    return out;
}

std::vector<std::string_view> lines(char const* body) {
    std::vector<std::string_view> out;
    std::string_view              b(body);
    while (!b.empty() && (b.front() == '\n' || b.front() == '\r')) b.remove_prefix(1);
    while (!b.empty()) {
        size_t const     n = b.find('\n');
        std::string_view l = b.substr(0, n);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        out.push_back(l);
        if (n == std::string_view::npos) break;
        b.remove_prefix(n + 1);
    }
    while (!out.empty() && out.back().empty()) out.pop_back();
    return out;
}

int matches(ManualChapter const& c, std::string const& q) {
    if (q.empty()) return 1;
    int n = lower(c.title).find(q) != std::string::npos ? 1 : 0;
    for (auto l : lines(c.body))
        if (lower(plain(l)).find(q) != std::string::npos) ++n;
    return n;
}

// One line of the body.
void drawLine(std::string_view l, std::string const& q, float wrap) {
    bool const   hit   = !q.empty() && lower(plain(l)).find(q) != std::string::npos;
    if (hit && state().scrollToHit) ImGui::SetScrollHereY(0.2f), state().scrollToHit = false;
    ImU32 const  color = hit ? ore::color::Yellow : ore::color::Text;
    auto* const  dl    = ImGui::GetWindowDrawList();
    if (l.empty()) {
        ImGui::Dummy({1, ore::s(6)});
        return;
    }
    if (l.starts_with("## ")) {
        ImGui::Dummy({1, ore::s(4)});
        std::string const t = plain(l.substr(3));
        fonts::note(t);
        ore::text(t.c_str(), hit ? ore::color::Yellow : ore::color::Text, fonts::bold());
        ImVec2 const p = ImGui::GetItemRectMin(), r = ImGui::GetItemRectMax();
        dl->AddLine({p.x, r.y + ore::s(2)}, {p.x + wrap, r.y + ore::s(2)}, ore::color::Outline, ore::s(1));
        ImGui::Dummy({1, ore::s(4)});
        return;
    }
    if (l.starts_with("- ")) {
        std::string const t = plain(l.substr(2));
        fonts::note(t);
        ImVec2 const at = ImGui::GetCursorScreenPos();
        float const  h  = ImGui::GetTextLineHeight();
        dl->AddCircleFilled({at.x + ore::s(8), at.y + h / 2}, ore::s(2.5f), ore::color::TextDim);
        ImGui::Indent(ore::s(20));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap - ore::s(20));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(color));
        ImGui::TextUnformatted(t.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::Unindent(ore::s(20));
        return;
    }
    if (l.starts_with("> ")) {
        std::string const t = plain(l.substr(2));
        fonts::note(t);
        ImVec2 const at = ImGui::GetCursorScreenPos();
        ImGui::Indent(ore::s(14));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap - ore::s(14));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(hit ? ore::color::Yellow : ore::color::TextDim));
        ImGui::TextUnformatted(t.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::Unindent(ore::s(14));
        dl->AddRectFilled({at.x + ore::s(2), at.y}, {at.x + ore::s(5), ImGui::GetItemRectMax().y}, ore::color::GreenEdge);
        return;
    }
    std::string const t = plain(l);
    fonts::note(t);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(color));
    ImGui::TextUnformatted(t.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

} // namespace

std::vector<ManualChapter> const& manualChapters(Lang lang) {
#define M(id, title, body) {id, title, body},
    static std::vector<ManualChapter> const hant = {
#include "Manual.zh_Hant.inc"
    };
    static std::vector<ManualChapter> const hans = {
#include "Manual.zh_Hans.inc"
    };
    static std::vector<ManualChapter> const en = {
#include "Manual.en.inc"
    };
#undef M
    return lang == Lang::Hans ? hans : lang == Lang::En ? en : hant;
}

std::vector<ManualChapter> const& manualChapters() { return manualChapters(language()); }

void openManual(char const* chapter) {
    auto& s = state();
    s.open = s.focus = true;
    if (chapter && *chapter) {
        s.chapter   = chapter;
        s.scrollTop = true;
        s.search[0] = 0;
    }
}

void drawManual() {
    auto& s = state();
    if (ImGui::IsKeyPressed(ImGuiKey_F1, false) && !ImGui::GetIO().WantTextInput) openManual();
    if (!s.open) return;
    auto& t = T();
    fonts::note(t.manualTitle);
    fonts::note(t.manualSearch);
    ImGuiViewport const* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize({std::min(ore::s(900), vp->WorkSize.x * 0.9f), std::min(ore::s(640), vp->WorkSize.y * 0.85f)}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos({vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y / 2}, ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    if (s.focus) ImGui::SetNextWindowFocus(), s.focus = false;
    std::string const title = std::string(t.manualTitle) + "###manual";
    if (!ImGui::Begin(title.c_str(), &s.open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        return;
    }
    auto const& chapters = manualChapters();
    // Search.
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##manualSearch", t.manualSearch, s.search, sizeof s.search);
    std::string const q = lower(s.search);
    if (q != s.lastQuery) {
        s.lastQuery = q;
        if (!q.empty()) { // the first chapter that has it, at the first place
            auto const here = std::find_if(chapters.begin(), chapters.end(), [&](ManualChapter const& c) { return s.chapter == c.id; });
            if (here == chapters.end() || matches(*here, q) == 0)
                for (auto const& c : chapters)
                    if (matches(c, q) > 0) {
                        s.chapter = c.id;
                        break;
                    }
            s.scrollTop = true, s.scrollToHit = true;
        }
    }
    // Chapters on the left.
    float const listW = std::clamp(ImGui::GetContentRegionAvail().x * 0.26f, ore::s(150), ore::s(240));
    ImGui::BeginChild("##chapters", {listW, 0}, ImGuiChildFlags_Borders);
    bool any = false;
    for (auto const& c : chapters) {
        int const n = matches(c, q);
        if (n == 0) continue;
        any                     = true;
        std::string const label = q.empty() ? std::string(c.title) : std::format("{}  ({})", c.title, n);
        fonts::note(label);
        if (ImGui::Selectable(label.c_str(), s.chapter == c.id)) s.chapter = c.id, s.scrollTop = true, s.scrollToHit = !q.empty();
    }
    if (!any) ore::textWrapped(t.manualNoMatch, ore::color::TextDim);
    ImGui::EndChild();
    ImGui::SameLine();
    // The chapter.
    ImGui::BeginChild("##chapter", {0, 0}, ImGuiChildFlags_Borders, ImGuiWindowFlags_None);
    if (s.scrollTop) ImGui::SetScrollY(0), s.scrollTop = false;
    auto it = std::find_if(chapters.begin(), chapters.end(), [&](ManualChapter const& c) { return s.chapter == c.id; });
    if (it == chapters.end()) it = chapters.begin();
    if (it != chapters.end()) {
        fonts::note(it->title);
        ore::text(it->title, ore::color::Text, fonts::title());
        ImGui::Spacing();
        float const wrap = ImGui::GetContentRegionAvail().x - ore::s(8);
        for (auto l : lines(it->body)) drawLine(l, q, wrap);
    }
    ImGui::EndChild();
    ImGui::End();
}

std::string manualMarkdown(Lang lang) {
    char const* const head[3][2] = {
        {"# Tessera Studio 說明書\n\n> 這份文件和程式裡的「說明書」（上方「說明」選單或 F1）內容相同，由 `TesseraStudio.exe --dump-manual` 產生。\n\n", "## 目錄\n\n"},
        {"# Tessera Studio 说明书\n\n> 这份文件和程序里的「说明书」（上方「帮助」菜单或 F1）内容相同，由 `TesseraStudio.exe --dump-manual` 生成。\n\n", "## 目录\n\n"},
        {"# Tessera Studio manual\n\n> The same text as the in-app manual (Help menu or F1), written by `TesseraStudio.exe --dump-manual`.\n\n", "## Contents\n\n"},
    };
    int const   l   = lang == Lang::Hans ? 1 : lang == Lang::En ? 2 : 0;
    std::string out = std::string(head[l][0]) + head[l][1];
    int         i   = 0;
    for (auto const& c : manualChapters(lang)) out += std::format("{}. [{}](#{})\n", ++i, c.title, c.id);
    for (auto const& c : manualChapters(lang)) {
        out += std::format("\n<a id=\"{}\"></a>\n\n## {}\n\n", c.id, c.title);
        for (auto l : lines(c.body)) {
            if (l.starts_with("## ")) out += "### " + std::string(l.substr(3)) + "\n";
            else out += std::string(l) + "\n";
        }
    }
    return out;
}

} // namespace tessera::studio
