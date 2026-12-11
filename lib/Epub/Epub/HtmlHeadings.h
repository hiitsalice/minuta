#pragma once

#include <Print.h>

#include <cstdint>
#include <string>
#include <vector>

// Helpers for books that have no usable chapter list: the chapters are found from the headings
// inside the book's own pages ("CHAPTER V") and jumped to through an anchor on that heading.
namespace HtmlHeadings {

// Anchor given to a heading that has no id of its own: "mh_<position of the heading in its file>".
std::string generatedAnchor(int headingIndex);
bool isGeneratedAnchor(const std::string& anchor);

// Splits a stream of HTML into tags and text, byte by byte, without holding the file in memory.
class TagStream : public Print {
 public:
  size_t write(uint8_t c) override;
  size_t write(const uint8_t* buffer, size_t size) override;
  // Call once the whole file has been written.
  virtual void finish();

 protected:
  virtual void onText(char c) = 0;
  virtual void onTag(std::string& tag) = 0;  // a complete "<...>"; the handler may change it

 private:
  void feed(char c);
  std::string tag;
  bool inTag = false;
};

// A chapter heading ("CHAPTER V") or a front-matter section ("BIOGRAPHICAL NOTE") found in a file.
struct Entry {
  std::string title;      // heading text ("CHAPTER V")
  std::string titleLine;  // the bold title line right below a chapter heading, "" when there is none
  std::string anchor;     // id the entry can be jumped to
  bool isChapter = false;
};

// Keeps the first bytes written to it: the heading, "by ..." line or title of a page is right at its top.
class HeadCapture : public Print {
 public:
  size_t write(uint8_t byte) override {
    if (data.size() < LIMIT) data.push_back(static_cast<char>(byte));
    return 1;
  }
  size_t write(const uint8_t* buffer, size_t size) override {
    for (size_t i = 0; i < size && data.size() < LIMIT; i++) data.push_back(static_cast<char>(buffer[i]));
    return size;
  }
  std::string data;

 private:
  static constexpr size_t LIMIT = 4096;
};

// One pass over a spine file. It finds the chapters and front-matter sections (entries) and, when given an
// output, copies the file with these changes:
//   - headings without an id get the id generatedAnchor(position) (setInjectIds)
//   - a front-matter section name ("BIOGRAPHICAL NOTE") gets an id
// Scanning (no output) and copying run the same code, so the anchors always match.
class Pass : public TagStream {
 public:
  explicit Pass(Print* out = nullptr) : out(out) {}
  void setInjectIds(bool value) { injectIds = value; }
  void finish() override;

  std::vector<Entry> entries;

 protected:
  void onText(char c) override;
  void onTag(std::string& tag) override;

 private:
  enum class HoldKind { None, Paragraph, Heading };

  void emit(const std::string& text);
  void flush();
  void startHold(HoldKind kind, const std::string& openTag);
  void resolveHold(bool complete);
  void finishHeading();

  Print* out;
  std::string buffer;
  bool injectIds = true;

  int headingCount = 0;
  int sectionCount = 0;
  int headingIndex = 0;
  bool inHeading = false;
  std::string headingText;
  std::string headingId;
  bool chapterWaiting = false;  // the next paragraph may be the chapter's title line

  // A paragraph or heading is held back until it is complete, to decide what to do with it.
  HoldKind holdKind = HoldKind::None;
  bool holdBold = false;
  std::string hold;
  std::string holdText;
};

}  // namespace HtmlHeadings
