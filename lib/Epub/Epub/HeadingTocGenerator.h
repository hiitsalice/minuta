#pragma once

#include "BookMetadataCache.h"
#include "Epub.h"

// Two fixes for books whose table of contents is missing something:
//  - a contents page the book does not list gets an entry ("Contents") where it appears in the book
//  - a book without a usable chapter list gets one built from the "CHAPTER V" headings in its pages.
namespace HeadingTocGenerator {

// A table of contents with fewer entries than this is treated as unusable.
constexpr int MIN_USABLE_TOC_ENTRIES = 3;

// Run once per book, after beginTocPass() and before the table of contents is parsed: looks for the book's own
// contents page, by its file name or by the first few pages of the book (not the whole book), and tells the cache
// so that it can list it.
void prepare(const Epub& epub, BookMetadataCache& cache);

// Scans the spine for chapter headings and, when it finds at least two, replaces the entries of the current TOC
// pass with one entry per chapter. Call between beginTocPass() and endTocPass(), for a book with fewer than
// MIN_USABLE_TOC_ENTRIES entries only: it has to read the whole book.
void generate(const Epub& epub, BookMetadataCache& cache);

// True when the TOC points into this spine item at an id that was generated (see HtmlHeadings::Pass).
bool hasGeneratedAnchors(const Epub& epub, int spineIndex);

}  // namespace HeadingTocGenerator
