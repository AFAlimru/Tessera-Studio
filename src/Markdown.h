// Tessera Studio - simple Markdown drawn with ImGui (the update window's release notes).
#pragma once

#include <string>

namespace tessera::studio {

// Headings, lists (also numbered and nested), quotes, code, bold, links and lines across; what else there is
// shows as plain text. `width`: where lines wrap. Clicking a link opens it in the browser (http and https only).
void drawMarkdown(std::string const& text, float width);

} // namespace tessera::studio
