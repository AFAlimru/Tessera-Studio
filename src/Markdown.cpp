#include "Markdown.h"

#include "ui/Fonts.h"
#include "ui/OreTheme.h"

#include <Windows.h>
#include <shellapi.h>

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <string_view>
#include <vector>

namespace tessera::studio {

namespace ore   = tessera::ui::ore;
namespace fonts = tessera::ui::fonts;

namespace {

struct Run {
    std::string text;
    bool        bold = false, code = false;
    std::string url;
};

bool isWeb(std::string_view s) { return s.starts_with("https://") || s.starts_with("http://"); }

// The marks inside one paragraph: **bold**, `code`, [text](address), ![picture](address), bare addresses.
std::vector<Run> inlineRuns(std::string_view s, bool bold) {
    std::vector<Run> out;
    Run              cur;
    cur.bold   = bold;
    auto flush = [&] {
        if (!cur.text.empty()) out.push_back(cur);
        cur.text.clear();
    };
    for (size_t i = 0; i < s.size();) {
        std::string_view const rest = s.substr(i);
        if (rest[0] == '\\' && rest.size() > 1 && std::ispunct(static_cast<unsigned char>(rest[1]))) {
            cur.text += rest[1], i += 2;
            continue;
        }
        if (rest[0] == '`') {
            size_t const end = rest.find('`', 1);
            if (end != std::string_view::npos) {
                flush();
                out.push_back({std::string(rest.substr(1, end - 1)), cur.bold, true, {}});
                i += end + 1;
                continue;
            }
        }
        if (rest.starts_with("**") || rest.starts_with("__")) {
            bool const closes = cur.bold != bold;
            if (closes || rest.find(rest.substr(0, 2), 2) != std::string_view::npos) {
                flush();
                cur.bold = closes ? bold : true;
                i += 2;
                continue;
            }
        }
        if (rest[0] == '*' && rest.size() > 2 && rest[1] != ' ' && rest[1] != '*') { // *emphasis*: shown plain
            size_t const end = rest.find('*', 1);
            if (end != std::string_view::npos && rest[end - 1] != ' ') {
                auto const inner = inlineRuns(rest.substr(1, end - 1), cur.bold);
                flush();
                out.insert(out.end(), inner.begin(), inner.end());
                i += end + 1;
                continue;
            }
        }
        bool const picture = rest.starts_with("![");
        if (picture || rest[0] == '[') {
            size_t const close = rest.find("](");
            size_t const end   = close == std::string_view::npos ? close : rest.find(')', close);
            if (end != std::string_view::npos && rest.substr(0, close).find('\n') == std::string_view::npos) {
                std::string_view const label = rest.substr(picture ? 2 : 1, close - (picture ? 2 : 1));
                std::string_view const url   = rest.substr(close + 2, end - close - 2);
                flush();
                std::string shown;
                for (auto const& r : inlineRuns(label, false)) shown += r.text;
                out.push_back({shown.empty() ? std::string(url) : shown, cur.bold, false, isWeb(url) ? std::string(url) : std::string{}});
                i += end + 1;
                continue;
            }
        }
        if (isWeb(rest) || (rest[0] == '<' && isWeb(rest.substr(1)))) {
            bool const angle = rest[0] == '<';
            size_t     end   = angle ? 1 : 0;
            while (end < rest.size() && static_cast<unsigned char>(rest[end]) > 0x20 && static_cast<unsigned char>(rest[end]) < 0x80 && rest[end] != '>' &&
                   rest[end] != ')')
                ++end;
            size_t stop = end;
            while (!angle && stop > 8 && (rest[stop - 1] == '.' || rest[stop - 1] == ',')) --stop; // the sentence's own
            std::string const url(rest.substr(angle ? 1 : 0, stop - (angle ? 1 : 0)));
            flush();
            out.push_back({url, cur.bold, false, url});
            i += stop + (angle && end < rest.size() && rest[end] == '>' ? 1 : 0);
            continue;
        }
        cur.text += rest[0], ++i;
    }
    flush();
    return out;
}

size_t charLength(char c) {
    auto const u = static_cast<unsigned char>(c);
    return u >= 0xF0 ? 4 : u >= 0xE0 ? 3 : u >= 0xC0 ? 2 : 1;
}

// Where a line may break: Latin words stay whole, Chinese breaks between any two characters, but closing
// punctuation never starts a line.
std::vector<std::string> pieces(std::string const& text) {
    std::vector<std::string> out;
    bool                     joins = false; // the next character belongs to the last piece
    for (size_t i = 0; i < text.size();) {
        size_t const      n = std::min(charLength(text[i]), text.size() - i);
        std::string const c = text.substr(i, n);
        i += n;
        static std::string_view const closing = "，。、；：！？）」』】》…·";
        bool const wide = n >= 3, closes = wide && closing.find(c) != std::string_view::npos;
        if (c == " ") {
            out.push_back(c), joins = false;
        } else if (!out.empty() && (closes || (!wide && joins)) && out.back() != " ") {
            out.back() += c, joins = !wide;
        } else {
            out.push_back(c), joins = !wide;
        }
    }
    return out;
}

// One paragraph, wrapped at `width` from the cursor.
void paragraph(std::vector<Run> const& runs, float width, ImU32 color, ImFont* font = nullptr) {
    ImVec2 const start = ImGui::GetCursorScreenPos();
    auto* const  dl    = ImGui::GetWindowDrawList();
    ImFont*      base  = font ? font : ImGui::GetFont();
    float const  lineH = base->FontSize + ore::s(4);
    float        x = 0, y = 0;
    std::string  open;
    ImVec2 const mouse = ImGui::GetIO().MousePos;
    bool const   here  = ImGui::IsWindowHovered();
    for (auto const& r : runs) {
        fonts::note(r.text);
        ImFont* const f    = font ? font : r.bold && fonts::bold() ? fonts::bold() : ImGui::GetFont();
        auto const    measure = [&](std::string const& s) { return f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, s.c_str()).x; };
        auto const    place = [&](std::string const& p, float w) {
            ImVec2 const at{start.x + x, start.y + y};
            ImVec2 const to{at.x + w, at.y + lineH};
            if (r.code) dl->AddRectFilled({at.x, at.y}, {to.x, to.y - ore::s(2)}, ore::color::Inset, ore::s(2));
            bool const link = !r.url.empty(), over = link && here && mouse.x >= at.x && mouse.x < to.x && mouse.y >= at.y && mouse.y < to.y;
            ImU32 const c   = link ? ore::color::GreenEdge : r.code ? ore::color::Yellow : color;
            dl->AddText(f, f->FontSize, at, c, p.c_str());
            if (link) dl->AddLine({at.x, at.y + f->FontSize + 1}, {to.x, at.y + f->FontSize + 1}, c, over ? 2.f : 1.f);
            if (over) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ore::tooltip(r.url.c_str());
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) open = r.url;
            }
            x += w;
        };
        for (auto const& p : pieces(r.text)) {
            float const w = measure(p);
            if (x > 0 && x + w > width) {
                x = 0, y += lineH;
                if (p == " ") continue;
            }
            if (w <= width) {
                place(p, w);
                continue;
            }
            for (size_t i = 0; i < p.size();) { // longer than a line (an address): broken anywhere
                std::string part;
                while (i < p.size()) {
                    std::string const next = part + p.substr(i, charLength(p[i]));
                    if (!part.empty() && x + measure(next) > width) break;
                    part = next, i += charLength(p[i]);
                }
                place(part, measure(part));
                if (i < p.size()) x = 0, y += lineH;
            }
        }
    }
    ImGui::Dummy({width, y + lineH});
    if (!open.empty()) ShellExecuteA(nullptr, "open", open.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// How long the list mark at the start is ("- ", "12. "), 0 when there is none.
size_t listMark(std::string_view s) {
    if (s.size() > 1 && (s[0] == '-' || s[0] == '*' || s[0] == '+') && s[1] == ' ') return 2;
    size_t d = 0;
    while (d < s.size() && d < 4 && std::isdigit(static_cast<unsigned char>(s[d]))) ++d;
    return d && d + 1 < s.size() && (s[d] == '.' || s[d] == ')') && s[d + 1] == ' ' ? d + 2 : 0;
}

bool isRule(std::string_view s) {
    return s.size() >= 3 && (s[0] == '-' || s[0] == '*' || s[0] == '_') && std::all_of(s.begin(), s.end(), [&](char c) { return c == s[0]; });
}

} // namespace

void drawMarkdown(std::string const& text, float width) {
    std::vector<std::string_view> lines;
    for (std::string_view b = text; !b.empty();) {
        size_t const n = b.find('\n');
        lines.push_back(b.substr(0, n));
        if (n == std::string_view::npos) break;
        b.remove_prefix(n + 1);
    }
    bool fence = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string_view const raw = lines[i], l = trimmed(raw);
        if (l.starts_with("```")) {
            fence = !fence;
            continue;
        }
        if (fence) {
            paragraph({{std::string(raw.ends_with('\r') ? raw.substr(0, raw.size() - 1) : raw), false, true, {}}}, width, ore::color::Text);
            continue;
        }
        if (l.empty()) {
            ImGui::Dummy({1, ore::s(4)});
            continue;
        }
        if (l.starts_with("<!--") && l.ends_with("-->")) continue;
        size_t hashes = 0;
        while (hashes < l.size() && l[hashes] == '#') ++hashes;
        if (hashes >= 1 && hashes <= 6 && hashes < l.size() && l[hashes] == ' ') {
            paragraph(inlineRuns(trimmed(l.substr(hashes)), true), width, ore::color::Text, fonts::bold());
            if (hashes <= 2) {
                ImVec2 const p = ImGui::GetItemRectMin(), q = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddLine({p.x, q.y}, {p.x + width, q.y}, ore::color::Outline, ore::s(1));
                ImGui::Dummy({1, ore::s(2)});
            }
            continue;
        }
        if (isRule(l)) {
            ImVec2 const p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine({p.x, p.y + ore::s(4)}, {p.x + width, p.y + ore::s(4)}, ore::color::Outline, ore::s(1));
            ImGui::Dummy({1, ore::s(8)});
            continue;
        }
        if (l[0] == '>') {
            ImVec2 const at = ImGui::GetCursorScreenPos();
            ImGui::Indent(ore::s(14));
            paragraph(inlineRuns(trimmed(l.substr(1)), false), width - ore::s(14), ore::color::TextDim);
            ImGui::Unindent(ore::s(14));
            ImGui::GetWindowDrawList()->AddRectFilled({at.x + ore::s(2), at.y}, {at.x + ore::s(5), ImGui::GetItemRectMax().y}, ore::color::GreenEdge);
            continue;
        }
        if (size_t const mark = listMark(l)) {
            size_t lead = 0;
            while (lead < raw.size() && (raw[lead] == ' ' || raw[lead] == '\t')) lead += 1;
            float const  in = ore::s(12) * float(std::min<size_t>(lead / 2, 4)), body = in + ore::s(mark > 2 ? 28 : 20);
            ImVec2 const at = ImGui::GetCursorScreenPos();
            float const  h  = ImGui::GetFont()->FontSize;
            if (mark == 2) ImGui::GetWindowDrawList()->AddCircleFilled({at.x + in + ore::s(8), at.y + h / 2 + 1}, ore::s(2.5f), ore::color::TextDim);
            else ImGui::GetWindowDrawList()->AddText({at.x + in, at.y}, ore::color::TextDim, l.data(), l.data() + mark - 1);
            std::string_view item = trimmed(l.substr(mark));
            char const*      box  = item.starts_with("[ ] ") ? "☐ " : item.starts_with("[x] ") || item.starts_with("[X] ") ? "☑ " : nullptr;
            std::string      s    = box ? box + std::string(item.substr(4)) : std::string(item);
            ImGui::Indent(body);
            paragraph(inlineRuns(s, false), width - body, ore::color::Text);
            ImGui::Unindent(body);
            continue;
        }
        paragraph(inlineRuns(l, false), width, ore::color::Text);
    }
}

} // namespace tessera::studio
