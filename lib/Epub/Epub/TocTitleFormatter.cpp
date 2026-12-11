#include "TocTitleFormatter.h"

#include <cctype>
#include <cstddef>
#include <cstdint>

namespace {
constexpr int MAX_ROMAN_VALUE = 200;

const char* const NUMBER_WORDS[] = {
    "zero",      "one",        "two",        "three",     "four",      "five",        "six",        "seven",
    "eight",     "nine",       "ten",        "eleven",    "twelve",    "thirteen",    "fourteen",   "fifteen",
    "sixteen",   "seventeen",  "eighteen",   "nineteen",  "twenty",    "thirty",      "forty",      "fifty",
    "sixty",     "seventy",    "eighty",     "ninety",    "hundred",   "first",       "second",     "third",
    "fourth",    "fifth",      "sixth",      "seventh",   "eighth",    "ninth",       "tenth",      "eleventh",
    "twelfth",   "thirteenth", "fourteenth", "fifteenth", "sixteenth", "seventeenth", "eighteenth", "nineteenth",
    "twentieth", "thirtieth",  "fortieth",   "fiftieth",  "hundredth"};
const char* const KEYWORDS[] = {"act", "part", "book", "chapter", "section"};

bool isSpace(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::string trim(const std::string& s) {
  size_t begin = 0;
  size_t end = s.size();
  while (begin < end && isSpace(s[begin])) begin++;
  while (end > begin && isSpace(s[end - 1])) end--;
  return s.substr(begin, end - begin);
}

std::string lowerAscii(std::string s) {
  for (auto& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

std::string toRoman(int value) {
  static const struct {
    int value;
    const char* text;
  } PARTS[] = {{1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"}, {100, "C"}, {90, "XC"}, {50, "L"},
               {40, "XL"},  {10, "X"},   {9, "IX"},  {5, "V"},    {4, "IV"},  {1, "I"}};
  std::string out;
  for (const auto& part : PARTS) {
    while (value >= part.value) {
      out += part.text;
      value -= part.value;
    }
  }
  return out;
}

int romanValue(const std::string& word) {
  int total = 0;
  for (size_t i = 0; i < word.size(); i++) {
    int value = 0;
    switch (word[i]) {
      case 'I':
        value = 1;
        break;
      case 'V':
        value = 5;
        break;
      case 'X':
        value = 10;
        break;
      case 'L':
        value = 50;
        break;
      case 'C':
        value = 100;
        break;
      case 'D':
        value = 500;
        break;
      case 'M':
        value = 1000;
        break;
      default:
        return -1;
    }
    int next = 0;
    if (i + 1 < word.size()) {
      switch (word[i + 1]) {
        case 'V':
          next = 5;
          break;
        case 'X':
          next = 10;
          break;
        case 'L':
          next = 50;
          break;
        case 'C':
          next = 100;
          break;
        case 'D':
          next = 500;
          break;
        case 'M':
          next = 1000;
          break;
        default:
          next = 0;
          break;
      }
    }
    total += value < next ? -value : value;
  }
  return total;
}

bool isRomanNumeral(const std::string& word) {
  std::string upper;
  for (const char c : word) upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  const int value = romanValue(upper);
  // Only canonical numerals (so "MIX" style words and "CIVIL" are not mistaken for numbers).
  return value > 0 && value <= MAX_ROMAN_VALUE && toRoman(value) == upper;
}

bool isNumberWord(const std::string& word) {
  const std::string lower = lowerAscii(word);
  for (const char* candidate : NUMBER_WORDS) {
    if (lower == candidate) return true;
  }
  return false;
}

bool isKeyword(const std::string& word) {
  const std::string lower = lowerAscii(word);
  for (const char* candidate : KEYWORDS) {
    if (lower == candidate) return true;
  }
  return false;
}

bool isDigits(const std::string& word) {
  if (word.empty()) return false;
  for (const char c : word) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

// "twenty-one" -> every hyphen-separated part must be a number word.
bool isNumberWordCompound(const std::string& word) {
  size_t start = 0;
  while (start <= word.size()) {
    size_t dash = word.find('-', start);
    if (dash == std::string::npos) dash = word.size();
    if (!isNumberWord(word.substr(start, dash - start))) return false;
    start = dash + 1;
  }
  return true;
}

// The leading "Chapter 3:" / "One:" / "1." / "First Act:" / "Part Two -" part of a title.
struct Label {
  bool matched = false;

  size_t end = 0;  // where the real title starts
};

bool isTerminator(const char c) { return c == ':' || c == ')' || c == '.'; }

// Number words and roman numerals are ambiguous on their own ("I Go Psychic", "Two Little Boys"), so
// they only count as a label when something else confirms it: a separator, a keyword (Chapter, Part,
// Act...), a digit number, or the label being the whole title.
Label parseLabel(const std::string& title) {
  Label label;
  size_t pos = 0;
  bool sawNumber = false;
  bool sawDigits = false;
  bool sawDigitOrRoman = false;
  bool sawKeyword = false;
  bool sawSeparator = false;
  size_t end = 0;

  while (pos < title.size()) {
    while (pos < title.size() && isSpace(title[pos])) pos++;
    size_t wordEnd = pos;
    while (wordEnd < title.size() && !isSpace(title[wordEnd]) && !isTerminator(title[wordEnd])) wordEnd++;
    const std::string word = title.substr(pos, wordEnd - pos);
    if (word.empty()) break;

    // "THE SECOND PART": a leading "the" does not stop a label.
    if (end == 0 && lowerAscii(word) == "the") {
      pos = wordEnd;
      continue;
    }

    // A label holds one number: in "1 I Go to Styles" the "I" belongs to the title.
    if (isKeyword(word)) {
      sawKeyword = true;
    } else if (isDigits(word)) {
      if (sawNumber) break;
      sawNumber = true;
      sawDigits = true;
    } else if (isNumberWordCompound(word) && !(sawNumber && sawDigitOrRoman)) {
      sawNumber = true;
    } else if (isRomanNumeral(word) && !sawNumber) {
      sawNumber = true;
      sawDigitOrRoman = true;
    } else {
      break;
    }
    if (isDigits(word)) sawDigitOrRoman = true;
    pos = wordEnd;
    end = pos;

    if (pos < title.size() && isTerminator(title[pos])) {
      // A dot only ends a label when a space follows it ("1. Title"), not inside "1.5".
      if (title[pos] != '.' || pos + 1 == title.size() || isSpace(title[pos + 1])) {
        sawSeparator = true;
        end = pos + 1;
        break;
      }
    }
  }

  if (end == 0 || !sawNumber) return label;
  const bool wholeTitle = trim(title.substr(end)).empty();
  if (!(sawSeparator || sawKeyword || sawDigits || wholeTitle)) return label;

  // A dash after the label ("Part Two - The Facts") is part of the label too.
  size_t after = end;
  while (after < title.size() && isSpace(title[after])) after++;
  if (after + 1 < title.size() && title[after] == '-' && isSpace(title[after + 1])) {
    after++;
  } else if (after + 3 < title.size() && static_cast<unsigned char>(title[after]) == 0xE2 &&
             static_cast<unsigned char>(title[after + 1]) == 0x80 &&
             (static_cast<unsigned char>(title[after + 2]) == 0x93 ||
              static_cast<unsigned char>(title[after + 2]) == 0x94) &&
             isSpace(title[after + 3])) {
    after += 3;
  } else {
    after = end;
  }
  label.matched = true;
  label.end = after;
  return label;
}

// True when the letter at `i` starts a word (after a space, hyphen, bracket or opening quote).
bool startsWord(const std::string& s, const size_t i) {
  if (i == 0) return true;
  const auto prev = static_cast<unsigned char>(s[i - 1]);
  if (prev == ' ' || prev == '-' || prev == '"' || prev == '(' || prev == '[' || prev == '/') return true;
  // Curly opening quotes: U+201C and U+2018 (E2 80 9C / E2 80 98).
  if ((prev == 0x9C || prev == 0x98) && i >= 3 && static_cast<unsigned char>(s[i - 3]) == 0xE2 &&
      static_cast<unsigned char>(s[i - 2]) == 0x80) {
    return true;
  }
  // A leading apostrophe ("'Tis") starts a word, an inner one ("Crow's", "L'Envoi") does not.
  if (prev == '\'') return i == 1 || !std::isalnum(static_cast<unsigned char>(s[i - 2]));
  return false;
}
}  // namespace

bool TocTitleFormatter::startsWithNumberLabel(const std::string& title) { return parseLabel(trim(title)).matched; }

std::string TocTitleFormatter::toTitleCase(std::string title) {
  bool hasLower = false;
  bool hasUpper = false;
  for (const char c : title) {
    if (c >= 'a' && c <= 'z') hasLower = true;
    if (c >= 'A' && c <= 'Z') hasUpper = true;
  }
  if (!hasLower && hasUpper) title = lowerAscii(title);

  for (size_t i = 0; i < title.size(); i++) {
    if (title[i] >= 'a' && title[i] <= 'z' && startsWord(title, i)) {
      title[i] = static_cast<char>(title[i] - 'a' + 'A');
    }
  }
  return title;
}
