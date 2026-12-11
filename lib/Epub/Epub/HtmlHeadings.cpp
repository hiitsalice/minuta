#include "HtmlHeadings.h"

#include <cstddef>

#include "TocTitleFormatter.h"

namespace HtmlHeadings {
namespace {
constexpr size_t MAX_TAG_CHARS = 2048;
constexpr size_t MAX_TEXT_CHARS = 200;
constexpr size_t MAX_TITLE_LINE_CHARS = 80;
constexpr size_t FLUSH_CHARS = 512;
constexpr size_t MAX_HOLD_CHARS = 1500;
const char GENERATED_PREFIX[] = "mh_";

struct TagInfo {
  std::string name;  // lowercase, without "<" or "/"
  bool close = false;
  bool heading = false;  // h1 - h4
};

bool isSpace(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

TagInfo parseTag(const std::string& tag) {
  TagInfo info;
  size_t i = 1;
  if (i < tag.size() && tag[i] == '/') {
    info.close = true;
    i++;
  }
  while (i < tag.size() &&
         ((tag[i] >= 'a' && tag[i] <= 'z') || (tag[i] >= 'A' && tag[i] <= 'Z') || (tag[i] >= '0' && tag[i] <= '9'))) {
    info.name += static_cast<char>(tag[i] >= 'A' && tag[i] <= 'Z' ? tag[i] - 'A' + 'a' : tag[i]);
    i++;
  }
  info.heading = info.name.size() == 2 && info.name[0] == 'h' && info.name[1] >= '1' && info.name[1] <= '4';
  return info;
}

// Value of an attribute such as id="x" (not data-id="x"), or "".
std::string attributeValue(const std::string& tag, const std::string& name) {
  size_t pos = 0;
  while ((pos = tag.find(name + "=", pos)) != std::string::npos) {
    if (pos > 0 && isSpace(tag[pos - 1])) {
      const size_t quote = pos + name.size() + 1;
      if (quote < tag.size() && (tag[quote] == '"' || tag[quote] == '\'')) {
        const size_t end = tag.find(tag[quote], quote + 1);
        if (end != std::string::npos) return tag.substr(quote + 1, end - quote - 1);
      }
      return "";
    }
    pos += name.size();
  }
  return "";
}

void appendUtf8(std::string& out, const uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

// Collapses whitespace, trims, and decodes the entities that show up in headings.
std::string cleanText(const std::string& raw) {
  static const struct {
    const char* name;
    uint32_t cp;
  } NAMED[] = {{"amp", '&'},      {"lt", '<'},       {"gt", '>'},       {"quot", '"'},     {"apos", '\''},
               {"nbsp", ' '},     {"rsquo", 0x2019}, {"lsquo", 0x2018}, {"rdquo", 0x201D}, {"ldquo", 0x201C},
               {"ndash", 0x2013}, {"mdash", 0x2014}, {"hellip", 0x2026}};
  std::string decoded;
  for (size_t i = 0; i < raw.size(); i++) {
    if (static_cast<unsigned char>(raw[i]) == 0xC2 && i + 1 < raw.size() &&
        static_cast<unsigned char>(raw[i + 1]) == 0xA0) {
      decoded += ' ';
      i++;
      continue;
    }
    if (raw[i] == '&') {
      const size_t semi = raw.find(';', i);
      if (semi != std::string::npos && semi - i <= 10) {
        const std::string entity = raw.substr(i + 1, semi - i - 1);
        uint32_t cp = 0;
        bool known = false;
        if (!entity.empty() && entity[0] == '#') {
          const bool hex = entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X');
          const std::string digits = entity.substr(hex ? 2 : 1);
          if (!digits.empty() && digits.size() <= 7) {
            cp = static_cast<uint32_t>(std::stoul(digits, nullptr, hex ? 16 : 10));
            known = cp > 0;
          }
        } else {
          for (const auto& named : NAMED) {
            if (entity == named.name) {
              cp = named.cp;
              known = true;
            }
          }
        }
        if (known) {
          appendUtf8(decoded, cp);
          i = semi;
          continue;
        }
      }
    }
    decoded += raw[i];
  }
  std::string out;
  bool pendingSpace = false;
  for (const char c : decoded) {
    if (isSpace(c) || static_cast<unsigned char>(c) == 0xA0) {
      pendingSpace = !out.empty();
    } else {
      if (pendingSpace) out += ' ';
      pendingSpace = false;
      out += c;
    }
  }
  return out;
}

bool looksLikeChapterHeading(const std::string& text) {
  if (text.size() < 7) return false;
  std::string start = text.substr(0, 7);
  for (auto& c : start) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return start == "chapter" && TocTitleFormatter::startsWithNumberLabel(text);
}

bool isFrontSectionName(const std::string& text) {
  std::string lower;
  for (const char ch : text) lower += static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
  while (!lower.empty() && (lower.back() == '.' || lower.back() == ' ')) lower.pop_back();
  for (const char* name : {"biographical note", "foreword", "preface", "introduction", "prologue", "epilogue",
                           "afterword", "author's note", "author\xE2\x80\x99s note"}) {
    if (lower == name) return true;
  }
  return false;
}
}  // namespace

std::string generatedAnchor(const int headingIndex) { return GENERATED_PREFIX + std::to_string(headingIndex); }

bool isGeneratedAnchor(const std::string& anchor) { return anchor.compare(0, 3, GENERATED_PREFIX) == 0; }

/* ---------------- TagStream ---------------- */

size_t TagStream::write(const uint8_t c) {
  feed(static_cast<char>(c));
  return 1;
}

size_t TagStream::write(const uint8_t* buffer, const size_t size) {
  for (size_t i = 0; i < size; i++) feed(static_cast<char>(buffer[i]));
  return size;
}

void TagStream::feed(const char c) {
  if (inTag) {
    tag += c;
    if (c == '>') {
      onTag(tag);
      tag.clear();
      inTag = false;
    } else if (tag.size() > MAX_TAG_CHARS) {
      for (const char t : tag) onText(t);  // not really a tag
      tag.clear();
      inTag = false;
    }
  } else if (c == '<') {
    inTag = true;
    tag = "<";
  } else {
    onText(c);
  }
}

void TagStream::finish() {
  for (const char t : tag) onText(t);
  tag.clear();
  inTag = false;
}

/* ---------------- Pass ---------------- */

void Pass::emit(const std::string& text) {
  if (!out) return;
  buffer += text;
  if (buffer.size() >= FLUSH_CHARS) flush();
}

void Pass::flush() {
  if (out && !buffer.empty()) {
    out->write(reinterpret_cast<const uint8_t*>(buffer.data()), buffer.size());
    buffer.clear();
  }
}

void Pass::startHold(const HoldKind kind, const std::string& openTag) {
  holdKind = kind;
  hold = openTag;
  holdText.clear();
  holdBold = false;
}

void Pass::onText(const char c) {
  if (holdKind != HoldKind::None) {
    hold += c;
    if (holdText.size() < MAX_TEXT_CHARS) holdText += c;
    if (hold.size() > MAX_HOLD_CHARS) resolveHold(false);
    return;
  }
  if (inHeading && headingText.size() < MAX_TEXT_CHARS) headingText += c;
  if (out) {
    buffer += c;
    if (buffer.size() >= FLUSH_CHARS) flush();
  }
}

void Pass::onTag(std::string& tag) {
  const TagInfo info = parseTag(tag);

  if (holdKind != HoldKind::None) {
    if (!info.close && (info.heading || info.name == "p")) {
      resolveHold(false);  // a new block starts: let the held one go and handle this tag normally
    } else {
      hold += tag;
      if (!info.close && (info.name == "strong" || info.name == "b") && holdText.empty()) holdBold = true;
      const bool closes = info.close && ((holdKind == HoldKind::Paragraph && info.name == "p") ||
                                         (holdKind == HoldKind::Heading && info.heading));
      if (closes) {
        resolveHold(true);
      } else if (hold.size() > MAX_HOLD_CHARS) {
        resolveHold(false);
      }
      return;
    }
  }

  if (info.heading) {
    if (!info.close) {
      chapterWaiting = false;
      headingIndex = headingCount++;
      headingId = attributeValue(tag, "id");
      if (headingId.empty() && out && injectIds) {
        size_t insertAt = tag.size() - 1;  // before the closing ">"
        if (insertAt > 0 && tag[insertAt - 1] == '/') insertAt--;
        tag.insert(insertAt, " id=\"" + generatedAnchor(headingIndex) + "\"");
      }
      inHeading = true;
      headingText.clear();
      emit(tag);
    } else {
      emit(tag);
      if (inHeading) {
        inHeading = false;
        finishHeading();
      }
    }
    return;
  }

  if (!info.close && info.name == "p" && (!out || injectIds)) {
    startHold(HoldKind::Paragraph, tag);
    return;
  }
  emit(tag);
}

void Pass::finishHeading() {
  const std::string text = cleanText(headingText);
  if (looksLikeChapterHeading(text)) {
    entries.push_back({text, "", headingId.empty() ? generatedAnchor(headingIndex) : headingId, true});
    chapterWaiting = true;
  } else {
    chapterWaiting = false;
  }
}

void Pass::resolveHold(const bool complete) {
  const HoldKind kind = holdKind;
  holdKind = HoldKind::None;
  const std::string raw = hold;
  hold.clear();
  const std::string text = cleanText(holdText);

  if (!complete) {
    chapterWaiting = false;
    emit(raw);
    return;
  }

  if (kind == HoldKind::Heading) {
    chapterWaiting = false;
    emit(raw);
    return;
  }

  // A paragraph.
  if (holdBold && !text.empty()) {
    if (chapterWaiting && text.size() <= MAX_TITLE_LINE_CHARS && !entries.empty()) {
      entries.back().titleLine = text;
      chapterWaiting = false;
      emit(raw);
      return;
    }
    if (isFrontSectionName(text)) {
      const size_t tagEnd = raw.find('>');
      const std::string sectionAnchor = "mh_s" + std::to_string(sectionCount++);
      entries.push_back({TocTitleFormatter::toTitleCase(text), "", sectionAnchor, false});
      std::string openTag = tagEnd == std::string::npos ? raw : raw.substr(0, tagEnd + 1);
      const std::string rest = tagEnd == std::string::npos ? "" : raw.substr(tagEnd + 1);
      size_t insertAt = openTag.size() - 1;
      if (insertAt > 0 && openTag[insertAt - 1] == '/') insertAt--;
      if (attributeValue(openTag, "id").empty()) openTag.insert(insertAt, " id=\"" + sectionAnchor + "\"");
      emit(openTag + rest);
      return;
    }
  }
  chapterWaiting = false;  // the first paragraph after the heading was not a title line
  emit(raw);
}

void Pass::finish() {
  TagStream::finish();
  if (holdKind != HoldKind::None) resolveHold(false);
  flush();
}

}  // namespace HtmlHeadings
