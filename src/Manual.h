// Tessera Studio - the manual: an in-app window (chapters, search) and the same text as a Markdown
// document (--dump-manual). The words live in Manual.zh_Hant.inc, Manual.zh_Hans.inc and Manual.en.inc.
#pragma once

#include "StudioText.h"

#include <string>
#include <string_view>
#include <vector>

namespace tessera::studio {

struct ManualChapter {
    char const* id;
    char const* title;
    char const* body;
};

std::vector<ManualChapter> const& manualChapters(); // in the interface language
std::vector<ManualChapter> const& manualChapters(Lang lang);
void                              openManual(char const* chapter = nullptr); // shows the window (at a chapter)
void                              drawManual();                              // once a frame
std::string                       manualMarkdown(Lang lang);                 // the whole manual as a document

} // namespace tessera::studio
