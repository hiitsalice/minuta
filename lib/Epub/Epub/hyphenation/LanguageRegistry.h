#pragma once

#include <cstddef>
#include <string>

#include "LanguageHyphenator.h"

struct LanguageEntry {
  const char* primaryTag;
  const LanguageHyphenator* hyphenator;
};

// Returns the English Liang-backed hyphenator for "en"; other languages return nullptr.
const LanguageHyphenator* getLanguageHyphenatorForPrimaryTag(const std::string& primaryTag);
