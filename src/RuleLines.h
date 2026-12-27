// Tessera Studio - a rule's .properties file line by line, for changing some of its lines and leaving the rest
// (comments, spacing, line ends, lines continued with "\") exactly as they are.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace tessera::studio {

struct RuleLine {
    std::string raw;        // as in the file, with its line end and the lines that continue it
    std::string key, value; // as written there (escapes kept, continuations joined); key empty: a comment or an empty line
};

// gap: what stands for a line break inside a value (OptiFine's CIT files follow Java: nothing; Tessera's CTM reader: a space).
inline std::vector<RuleLine> ruleLines(std::string_view text, std::string_view separators, std::string_view gap) {
    auto const blank = [](char c) { return c == ' ' || c == '\t' || c == '\f' || c == '\r'; };
    auto const trim  = [&](std::string s) {
        while (!s.empty() && blank(s.back()) && !(s.size() > 1 && s[s.size() - 2] == '\\')) s.pop_back();
        size_t i = 0;
        while (i < s.size() && blank(s[i])) ++i;
        return s.substr(i);
    };
    std::vector<RuleLine> out;
    for (size_t at = 0; at < text.size();) {
        RuleLine    l;
        std::string joined;
        for (bool more = true; more && at < text.size();) {
            size_t const      nl   = text.find('\n', at);
            size_t const      next = nl == std::string_view::npos ? text.size() : nl + 1;
            std::string_view  line = text.substr(at, (nl == std::string_view::npos ? text.size() : nl) - at);
            l.raw += text.substr(at, next - at);
            at = next;
            if (line.ends_with('\r')) line.remove_suffix(1);
            if (joined.empty() && l.raw.size() <= line.size() + 2 && line.starts_with("\xEF\xBB\xBF")) line.remove_prefix(3);
            std::string piece(line);
            if (!joined.empty()) piece = trim(piece);
            bool const comment = joined.empty() && [&] { auto const t = trim(piece); return !t.empty() && (t[0] == '#' || t[0] == '!'); }();
            size_t     slashes = 0;
            while (slashes < piece.size() && piece[piece.size() - 1 - slashes] == '\\') ++slashes;
            more = !comment && slashes % 2 == 1;
            if (more) piece.pop_back(), piece += gap;
            joined += piece;
            if (more && joined.empty()) joined = " "; // ("\" alone on a line)
        }
        std::string const line = trim(joined);
        if (!line.empty() && line[0] != '#' && line[0] != '!') {
            size_t cut = std::string::npos;
            for (char sep : separators) {
                for (size_t k = 0; k < line.size() && cut == std::string::npos; ++k) {
                    if (line[k] == '\\') ++k;
                    else if (line[k] == sep) cut = k;
                }
                if (cut != std::string::npos) break;
            }
            if (cut != std::string::npos) l.key = trim(line.substr(0, cut)), l.value = trim(line.substr(cut + 1));
        }
        out.push_back(std::move(l));
    }
    return out;
}

// The lines written back, `add` ("key=value") after them with the file's own line ends.
inline std::string joinLines(std::vector<RuleLine> const& lines, std::vector<std::string> const& add, bool crlf) {
    std::string const end = crlf ? "\r\n" : "\n";
    std::string       out;
    for (auto const& l : lines) out += l.raw;
    for (auto const& a : add) {
        if (!out.empty() && out.back() != '\n') out += end;
        out += a + end;
    }
    return out;
}

} // namespace tessera::studio
