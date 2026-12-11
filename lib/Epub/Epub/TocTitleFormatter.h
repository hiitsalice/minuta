#pragma once

#include <string>

// Reads the chapter labels that books write in headings ("Chapter 3", "One:", "II.", "12 Title"). Used to
// recognise the "CHAPTER V" headings of a book that has no chapter list.
class TocTitleFormatter {
 public:
  // True when the title starts with a chapter/act label.
  static bool startsWithNumberLabel(const std::string& title);

  // Capitalises the first letter of every word. ALL CAPS titles are lowercased first.
  static std::string toTitleCase(std::string title);
};
