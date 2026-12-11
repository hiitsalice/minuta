#pragma once

#include <string>

// Helpers that find a book's own contents page.
namespace TocPageBuilder {

// True when a spine file name looks like a contents page ("004_TOC.html", "9780061749926_Contents.xhtml").
bool isTocHref(const std::string& href);

// True when a table-of-contents title is the contents page itself ("Contents", "Table Of Contents").
bool isContentsTitle(const std::string& title);

// True when an HTML page starts (after <body>) with the heading "Contents" / "Table Of Contents".
bool startsWithContentsHeading(const std::string& html);

// File name (no folders) of the first link with an anchor near the top of a chapter file: chapters
// of most books link their heading back to the contents page, e.g. href="Contents.xhtml#ch_1".
std::string firstBackLinkFile(const std::string& html);

// True when two hrefs name the same file, ignoring folders and upper/lower case.
bool sameFileName(const std::string& a, const std::string& b);

}  // namespace TocPageBuilder
