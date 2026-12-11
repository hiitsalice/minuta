#include "HeadingTocGenerator.h"

#include <Logging.h>

#include "HtmlHeadings.h"
#include "TocPageBuilder.h"

namespace HeadingTocGenerator {
namespace {
constexpr size_t MAX_SPINE_ITEMS_SCANNED = 400;
constexpr size_t MIN_CHAPTERS = 2;
constexpr uint8_t ENTRY_LEVEL = 1;
constexpr size_t FRONT_PAGES_SCANNED = 8;  // the contents page is among the first pages of a book

// Spine index of the book's own contents page, or -1.
int findContentsSpine(const Epub& epub, const std::vector<std::string>& hrefs) {
  for (size_t i = 0; i < hrefs.size(); i++) {
    if (TocPageBuilder::isTocHref(hrefs[i])) return static_cast<int>(i);
  }
  std::vector<std::string> linkTargets;  // files that pages near the front link back to
  for (size_t i = 0; i < hrefs.size(); i++) {
    HtmlHeadings::HeadCapture head;
    epub.readItemContentsToStream(hrefs[i], head, 1024);
    if (TocPageBuilder::startsWithContentsHeading(head.data)) return static_cast<int>(i);
    const std::string target = TocPageBuilder::firstBackLinkFile(head.data);
    if (!target.empty() && !TocPageBuilder::sameFileName(target, hrefs[i])) linkTargets.push_back(target);
  }
  for (size_t i = 0; i < hrefs.size(); i++) {
    for (const auto& target : linkTargets) {
      if (TocPageBuilder::sameFileName(hrefs[i], target)) return static_cast<int>(i);
    }
  }
  return -1;
}
}  // namespace

void prepare(const Epub& epub, BookMetadataCache& cache) {
  const std::vector<std::string> hrefs = cache.spineHrefs(FRONT_PAGES_SCANNED);
  const int contentsSpine = hrefs.empty() ? -1 : findContentsSpine(epub, hrefs);
  if (contentsSpine >= 0) {
    cache.setContentsPage(contentsSpine, hrefs[contentsSpine]);
  }
}

void generate(const Epub& epub, BookMetadataCache& cache) {
  if (cache.spineItemCount() > static_cast<int>(MAX_SPINE_ITEMS_SCANNED)) {
    return;
  }
  const std::vector<std::string> hrefs = cache.spineHrefs();
  if (hrefs.empty()) {
    return;
  }

  struct Found {
    std::string href;
    HtmlHeadings::Entry entry;
  };
  std::vector<Found> found;
  size_t chapters = 0;
  for (const auto& href : hrefs) {
    HtmlHeadings::Pass pass;
    epub.readItemContentsToStream(href, pass, 1024);
    pass.finish();
    for (auto& entry : pass.entries) {
      if (entry.isChapter) chapters++;
      found.push_back({href, std::move(entry)});
    }
  }
  if (chapters < MIN_CHAPTERS) {
    return;
  }

  LOG_DBG("HTG", "No usable TOC: built %d entries from headings", static_cast<int>(found.size()));
  cache.resetTocEntries();
  for (const auto& item : found) {
    // "CHAPTER V" + the bold title line under it -> "CHAPTER V: The Rue St. Honore"
    std::string title = item.entry.title;
    if (!item.entry.titleLine.empty()) title += ": " + item.entry.titleLine;
    cache.createTocEntry(title, item.href, item.entry.anchor, ENTRY_LEVEL);
  }
}

bool hasGeneratedAnchors(const Epub& epub, const int spineIndex) {
  for (int i = 0; i < epub.getTocItemsCount(); i++) {
    const auto entry = epub.getTocItem(i);
    if (entry.spineIndex == spineIndex && HtmlHeadings::isGeneratedAnchor(entry.anchor)) {
      return true;
    }
  }
  return false;
}

}  // namespace HeadingTocGenerator
