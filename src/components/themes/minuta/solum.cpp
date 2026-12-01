#include "solum.h"

#include <GfxRenderer.h>
#include <HalStorage.h>

#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

#include "RecentBooksStore.h"
#include "components/UITheme.h"
#include "components/icons/cover.h"
#include "fontIds.h"

namespace {
constexpr int coverWidth = 360;
constexpr int textAreaWidth = 400;

std::string singleLineText(const std::string& text) {
  std::istringstream stream(text);
  std::string result;
  std::string word;

  while (stream >> word) {
    if (!result.empty()) {
      result += ' ';
    }
    result += word;
  }

  return result;
}
}  // namespace

void SolumTheme::drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                                     const int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                     bool& bufferRestored, std::function<bool()> storeCoverBuffer) const {
  const bool hasBook = !recentBooks.empty();

  const int tileWidth = coverWidth;
  const int tileX = rect.x + (rect.width - tileWidth) / 2;
  const int tileY = rect.y;
  const int coverHeight = SolumMetrics::values.homeCoverHeight;

  if (!hasBook) {
    renderer.drawRect(tileX, tileY, tileWidth, coverHeight, true);
    return;
  }

  const int index = std::clamp(selectorIndex, 0, static_cast<int>(recentBooks.size()) - 1);
  const RecentBook& book = recentBooks[index];

  if (!coverRendered) {
    bool hasCover = !book.coverBmpPath.empty();
    if (hasCover) {
      const std::string coverBmpPath = UITheme::getCoverThumbPath(book.coverBmpPath, coverHeight);
      HalFile file;
      if (Storage.openFileForRead("HOME", coverBmpPath, file)) {
        Bitmap bitmap(file);
        if (bitmap.parseHeaders() == BmpReaderError::Ok) {
          renderer.drawBitmapStretched(bitmap, tileX, tileY, tileWidth, coverHeight);
        } else {
          hasCover = false;
        }
        file.close();
      } else {
        hasCover = false;
      }
    }

    if (!hasCover) {
      renderer.fillRect(tileX, tileY + coverHeight / 3, tileWidth, 2 * coverHeight / 3, true);
      renderer.drawIcon(CoverIcon, tileX + tileWidth / 2 - 16, tileY + coverHeight / 2 - 16, 32);
    }

    coverBufferStored = storeCoverBuffer();
    coverRendered = coverBufferStored;
  }

  const int textAreaX = rect.x + (rect.width - textAreaWidth) / 2;

  const std::string titleText = singleLineText(book.title);
  const std::string title = renderer.truncatedText(
      UI_12_FONT_ID, titleText.c_str(), textAreaWidth, EpdFontFamily::BOLD);

  const int titleLineHeight = renderer.getLineHeight(UI_12_FONT_ID);
  const std::string authorText = singleLineText(book.author);
  const bool hasAuthor = !authorText.empty();

  constexpr int coverTextGap = 18;
  constexpr int authorTitleGap = 6;
  constexpr int titleAuthorGap = 6;
  const int titleTop = tileY + coverHeight + coverTextGap;
  const int authorY = titleTop + titleLineHeight + authorTitleGap;

  if (hasAuthor) {
    const std::string truncatedAuthor = renderer.truncatedText(
        UI_12_FONT_ID, authorText.c_str(), textAreaWidth, EpdFontFamily::ITALIC);
    const int authorWidth =
        renderer.getTextWidth(UI_12_FONT_ID, truncatedAuthor.c_str(),
                              EpdFontFamily::ITALIC);
    const int authorX = textAreaX + (textAreaWidth - authorWidth) / 2;

    renderer.drawText(UI_12_FONT_ID, authorX, authorY,
                      truncatedAuthor.c_str(), true, EpdFontFamily::ITALIC);
  }

  const int titleWidth =
      renderer.getTextWidth(UI_12_FONT_ID, title.c_str(), EpdFontFamily::BOLD);
  const int titleX = textAreaX + (textAreaWidth - titleWidth) / 2;

  renderer.drawText(UI_12_FONT_ID, titleX, titleTop,
                    title.c_str(), true, EpdFontFamily::BOLD);
}
