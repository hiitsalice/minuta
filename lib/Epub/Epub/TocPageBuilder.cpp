#include "TocPageBuilder.h"

#include <algorithm>
#include <cctype>
#include <cstddef>

namespace {

bool isSpace(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::string lowerAscii(std::string s) {
  for (auto& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

// The text of an HTML fragment: tags removed (each ends a word), entities decoded, whitespace collapsed.
std::string stripTags(const std::string& html) {
  std::string text;
  bool inTag = false;
  for (const char c : html) {
    if (c == '<') {
      inTag = true;
    } else if (c == '>') {
      inTag = false;
      text += ' ';  // a tag ends a word: "<h1>Contents</h1><p>x" must not read "Contentsx"
    } else if (!inTag) {
      text += c;
    }
  }
  const char* const ENTITIES[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&nbsp;", " "}, {"&#160;", " "}};
  for (const auto& entity : ENTITIES) {
    size_t at = 0;
    while ((at = text.find(entity[0], at)) != std::string::npos) {
      text.replace(at, std::string(entity[0]).size(), entity[1]);
      at += 1;
    }
  }
  std::string out;
  bool pendingSpace = false;
  for (const char c : text) {
    if (isSpace(c)) {
      pendingSpace = !out.empty();
    } else {
      if (pendingSpace) out += ' ';
      pendingSpace = false;
      out += c;
    }
  }
  return out;
}

std::string baseName(const std::string& href) {
  const size_t slash = href.find_last_of('/');
  return slash == std::string::npos ? href : href.substr(slash + 1);
}

}  // namespace

namespace TocPageBuilder {

bool isTocHref(const std::string& href) {
  std::string name = lowerAscii(baseName(href));
  const size_t dot = name.find_last_of('.');
  if (dot != std::string::npos) name = name.substr(0, dot);

  // Split on anything that is not a letter or digit and look for a "toc" / "contents" word.
  size_t start = 0;
  while (start <= name.size()) {
    size_t end = start;
    while (end < name.size() && std::isalnum(static_cast<unsigned char>(name[end]))) end++;
    const std::string word = name.substr(start, end - start);
    if (word == "toc" || word == "contents" || word == "tableofcontents") return true;
    start = end + 1;
  }
  return false;
}

bool isContentsTitle(const std::string& title) {
  const std::string lower = lowerAscii(title);
  return lower == "contents" || lower == "table of contents" || lower == "table of content" || lower == "toc" ||
         lower == "contents page";
}

bool startsWithContentsHeading(const std::string& html) {
  size_t pos = html.find("<body");
  if (pos == std::string::npos) return false;
  pos = html.find('>', pos);
  if (pos == std::string::npos) return false;
  const std::string text = lowerAscii(stripTags(html.substr(pos + 1)));
  for (const char* heading : {"table of contents", "contents"}) {
    const std::string h = heading;
    if (text.compare(0, h.size(), h) == 0 &&
        (text.size() == h.size() || !std::isalnum(static_cast<unsigned char>(text[h.size()])))) {
      return true;
    }
  }
  return false;
}

std::string firstBackLinkFile(const std::string& html) {
  constexpr size_t SCAN_CHARS = 3000;
  size_t pos = html.find("<body");
  if (pos == std::string::npos) pos = 0;
  const size_t limit = std::min(html.size(), pos + SCAN_CHARS);
  while ((pos = html.find("<a ", pos)) != std::string::npos && pos < limit) {
    const size_t end = html.find('>', pos);
    if (end == std::string::npos) break;
    const std::string tag = html.substr(pos, end - pos);
    pos = end;
    const size_t hrefAt = tag.find("href=\"");
    if (hrefAt == std::string::npos) continue;
    const size_t valueStart = hrefAt + 6;
    const size_t valueEnd = tag.find('"', valueStart);
    if (valueEnd == std::string::npos) continue;
    const std::string value = tag.substr(valueStart, valueEnd - valueStart);
    const size_t hash = value.find('#');
    if (hash == std::string::npos || hash == 0 || value.compare(0, 4, "http") == 0) continue;
    return baseName(value.substr(0, hash));
  }
  return "";
}

bool sameFileName(const std::string& a, const std::string& b) {
  return lowerAscii(baseName(a)) == lowerAscii(baseName(b));
}

}  // namespace TocPageBuilder
