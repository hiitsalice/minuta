#include "HomeActivity.h"

#include <Bitmap.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Txt.h>
#include <Utf8.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "../settings/ClearCacheActivity.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "RecentBooksStore.h"
#include "components/UITheme.h"
#include "fontIds.h"

int HomeActivity::getMenuItemCount() const {
  int count = 4;  // File Browser, Recents, File transfer, Settings
  if (!recentBooks.empty()) {
    count += recentBooks.size();
  }
  return count;
}

void HomeActivity::loadRecentBooks(int maxBooks) {
  recentBooks.clear();
  const auto& books = RECENT_BOOKS.getBooks();
  recentBooks.reserve(std::min(static_cast<int>(books.size()), maxBooks));

  for (const RecentBook& book : books) {
    // Limit to maximum number of recent books
    if (recentBooks.size() >= maxBooks) {
      break;
    }

    // Skip if file no longer exists
    if (RecentBooksStore::isMissing(book)) {
      continue;
    }

    recentBooks.push_back(book);
  }
}

void HomeActivity::loadRecentCovers(int coverHeight) {
  recentsLoading = true;
  bool showingLoading = false;
  Rect popupRect;

  int progress = 0;
  const int recentBookCount = static_cast<int>(recentBooks.size());
  // Solum displays one cover, so only prepare the selected book's thumbnail.
  // Quartum continues preparing all of its (at most four) visible books.
  const bool solum = SETTINGS.uiTheme == CrossPointSettings::UI_THEME::SOLUM;
  const int firstBookIndex = solum && recentBookCount > 0 ? std::clamp(selectorIndex, 0, recentBookCount - 1) : 0;
  const int endBookIndex = solum ? std::min(firstBookIndex + 1, recentBookCount) : recentBookCount;
  const int totalBooks = endBookIndex - firstBookIndex;

  // Home is drawn in portrait, but the loading popup reaches the panel before Home's first frame. When a rotated
  // reader is being replaced, draw the popup in that screen's orientation, over the reader page that is still on
  // screen, so the exit stays upright until Home's own frame replaces it.
  const auto homeOrientation = renderer.getOrientation();
  const auto panelOrientation = activityManager.previousRenderOrientation();
  const bool panelRotated = panelOrientation != homeOrientation;

  auto updateLoadingProgress = [&]() {
    if (panelRotated) {
      renderer.setOrientation(panelOrientation);
    }

    if (!showingLoading) {
      showingLoading = true;
      popupRect = GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
    }

    const int percentage = 10 + (progress * 90 / totalBooks);
    GUI.fillPopupProgress(renderer, popupRect, percentage);

    if (panelRotated) {
      renderer.setOrientation(homeOrientation);
    }
  };

  for (int bookIndex = firstBookIndex; bookIndex < endBookIndex; ++bookIndex) {
    RecentBook& book = recentBooks[static_cast<size_t>(bookIndex)];
    if (FsHelpers::hasEpubExtension(book.path)) {
      // EPUB thumbnails use their existing height-specific cache paths.
      if (!book.coverBmpPath.empty()) {
        const std::string coverPath = UITheme::getCoverThumbPath(book.coverBmpPath, coverHeight);

        if (!Storage.exists(coverPath.c_str())) {
          Epub epub(book.path, "/.crosspoint");

          // Skip loading CSS since we only need metadata and the cover here.
          epub.load(false, true);

          updateLoadingProgress();

          const bool success = epub.generateThumbBmp(coverHeight);
          if (!success) {
            RECENT_BOOKS.updateBook(book.path, book.title, book.author, "");
            book.coverBmpPath = "";
          }

          coverRendered = false;
          requestUpdate();
        }
      }
    } else if (FsHelpers::hasMarkdownExtension(book.path)) {
      // Markdown covers use the existing txt_ cache and a single cover.bmp.
      // The path can be derived even when an older recent-book entry has
      // an empty coverBmpPath.
      Txt markdown(book.path, "/.crosspoint");
      const std::string generatedCoverPath = markdown.getCoverBmpPath();

      if (Storage.exists(generatedCoverPath.c_str())) {
        // Recover the stored path for existing Markdown cover caches.
        if (book.coverBmpPath != generatedCoverPath) {
          book.coverBmpPath = generatedCoverPath;
          RECENT_BOOKS.updateBook(book.path, book.title, book.author, generatedCoverPath);

          coverRendered = false;
          requestUpdate();
        }
      } else {
        const std::string sourceCoverPath = markdown.findCoverImage();

        // Txt::generateCoverBmp() currently supports BMP and JPG/JPEG,
        // but not PNG. Do not attempt a conversion it cannot perform.
        const bool supportedCover =
            FsHelpers::hasBmpExtension(sourceCoverPath) || FsHelpers::hasJpgExtension(sourceCoverPath);

        if (supportedCover) {
          updateLoadingProgress();

          const bool success = markdown.generateCoverBmp();

          if (success) {
            book.coverBmpPath = generatedCoverPath;
            RECENT_BOOKS.updateBook(book.path, book.title, book.author, generatedCoverPath);
          } else {
            book.coverBmpPath = "";
            RECENT_BOOKS.updateBook(book.path, book.title, book.author, "");
          }

          coverRendered = false;
          requestUpdate();
        } else if (!book.coverBmpPath.empty()) {
          // Remove a stale path when its generated cache or source cover
          // is no longer available.
          book.coverBmpPath = "";
          RECENT_BOOKS.updateBook(book.path, book.title, book.author, "");

          coverRendered = false;
          requestUpdate();
        }
      }
    }

    progress++;
  }

  recentsLoaded = true;
  recentsLoading = false;
}

void HomeActivity::onEnter() {
  Activity::onEnter();

  // Home may be entered more than once using the same activity instance.
  // Start each entry with a clean cover-rendering state.
  freeCoverBuffer();
  coverRendered = false;
  firstRenderDone = false;

  const auto& metrics = UITheme::getInstance().getMetrics();
  const int recentBooksLimit = SETTINGS.uiTheme == CrossPointSettings::UI_THEME::SOLUM
                                   ? static_cast<int>(RECENT_BOOKS.getBooks().size())
                                   : metrics.homeRecentBooksCount;
  loadRecentBooks(recentBooksLimit);

  const auto base = static_cast<int>(recentBooks.size());

  // Solum and Quartum are cover-only home screens. They must always enter
  // with the first book selected rather than inheriting a menu selection
  // such as Settings from the screen we returned from.
  const bool isCoverTheme = SETTINGS.uiTheme == CrossPointSettings::UI_THEME::SOLUM ||
                            SETTINGS.uiTheme == CrossPointSettings::UI_THEME::QUARTUM;

  selectorIndex =
      isCoverTheme ? 0 : (initialMenuItem == HomeMenuItem::NONE ? 0 : base + menuItemToIndex(initialMenuItem));

  // Trigger first update
  requestUpdate();
}

void HomeActivity::onExit() {
  Activity::onExit();

  // Free the stored cover buffer if any
  freeCoverBuffer();
}

bool HomeActivity::storeCoverBuffer() {
  // render() must have already set the cover rect; without it we'd be back to
  // cloning the whole framebuffer.
  if (coverRectW <= 0 || coverRectH <= 0) return false;
  freeCoverBuffer();
  const size_t needed = renderer.getRegionByteSize(coverRectX, coverRectY, coverRectW, coverRectH);
  if (needed == 0) return false;
  coverBuffer = static_cast<uint8_t*>(malloc(needed));
  if (!coverBuffer) {
    LOG_ERR("HOME", "OOM: cover buffer (%u bytes)", (unsigned)needed);
    return false;
  }
  coverBufferSize = needed;
  if (!renderer.copyRegionToBuffer(coverRectX, coverRectY, coverRectW, coverRectH, coverBuffer, coverBufferSize)) {
    free(coverBuffer);
    coverBuffer = nullptr;
    coverBufferSize = 0;
    return false;
  }
  return true;
}

bool HomeActivity::restoreCoverBuffer() {
  if (!coverBuffer || coverRectW <= 0 || coverRectH <= 0) return false;
  return renderer.copyBufferToRegion(coverRectX, coverRectY, coverRectW, coverRectH, coverBuffer, coverBufferSize);
}

void HomeActivity::freeCoverBuffer() {
  if (coverBuffer) {
    free(coverBuffer);
    coverBuffer = nullptr;
  }
  coverBufferSize = 0;
  coverBufferStored = false;
}

void HomeActivity::loop() {
  const int menuCount = getMenuItemCount();
  const auto& metrics = UITheme::getInstance().getMetrics();

  if (mappedInput.wasLongPressed(MappedInputManager::Button::Back, 700)) {
    startActivityForResult(std::make_unique<ClearCacheActivity>(renderer, mappedInput),
                           [this](const ActivityResult&) { onEnter(); });
    return;
  }

  auto activateSelection = [this] {
    const bool isCoverTheme = SETTINGS.uiTheme == CrossPointSettings::UI_THEME::SOLUM ||
                              SETTINGS.uiTheme == CrossPointSettings::UI_THEME::QUARTUM;
    if (isCoverTheme && recentBooks.empty()) {
      return;
    }
    if (selectorIndex < recentBooks.size()) {
      onSelectBook(recentBooks[selectorIndex].path);
      return;
    }
    const int menuIndex = selectorIndex - static_cast<int>(recentBooks.size());
    switch (indexToMenuItem(menuIndex)) {
      case HomeMenuItem::FILE_BROWSER:
        onFileBrowserOpen();
        break;
      case HomeMenuItem::RECENTS:
        onRecentsOpen();
        break;
      case HomeMenuItem::FILE_TRANSFER:
        onFileTransferOpen();
        break;
      case HomeMenuItem::SETTINGS_MENU:
        onSettingsOpen();
        break;
      default:
        break;
    }
  };

  if (SETTINGS.uiTheme != CrossPointSettings::UI_THEME::SOLUM &&
      SETTINGS.uiTheme != CrossPointSettings::UI_THEME::QUARTUM) {
    buttonNavigator.onNext([this, menuCount] {
      selectorIndex = ButtonNavigator::nextIndex(selectorIndex, menuCount);
      requestUpdate();
    });

    buttonNavigator.onPrevious([this, menuCount] {
      selectorIndex = ButtonNavigator::previousIndex(selectorIndex, menuCount);
      requestUpdate();
    });
  }

  if (SETTINGS.uiTheme == CrossPointSettings::UI_THEME::QUARTUM) {
    const int bookCount = static_cast<int>(recentBooks.size());

    // Quartum Home uses the logical front-button roles:
    // Browse / Read / Prev / Next.
    // MappedInputManager translates these through the user's remapping.
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      activityManager.goToBrowseMenu();
      return;
    }

    if (mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, 700)) {
      switchTheme(MappedInputManager::Button::Confirm);
      return;
    }

    if (bookCount > 0) {
      if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
        // Quartum's Read button may only open one of the visible books.
        // Never let an invalid/stale selector fall through to a home menu item.
        selectorIndex = std::clamp(selectorIndex, 0, bookCount - 1);
        onSelectBook(recentBooks[selectorIndex].path);
        return;
      }

      if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
        selectorIndex = (selectorIndex - 1 + bookCount) % bookCount;
        requestUpdate();
        return;
      }

      if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
        selectorIndex = (selectorIndex + 1) % bookCount;
        requestUpdate();
        return;
      }

      // Side Up/Down follow the visible Quartum layout.
      const bool upReleased = mappedInput.wasReleased(MappedInputManager::Button::Up);
      const bool downReleased = mappedInput.wasReleased(MappedInputManager::Button::Down);

      if (upReleased || downReleased) {
        if (bookCount == 2) {
          // One incomplete row: vertical movement behaves horizontally.
          selectorIndex = 1 - selectorIndex;
        } else if (bookCount == 3) {
          // Books 1 and 3 remain a column. From book 2, Up selects
          // book 1 and Down selects book 3 instead of targeting empty slot 4.
          if (selectorIndex == 1) {
            selectorIndex = upReleased ? 0 : 2;
          } else {
            selectorIndex = selectorIndex == 0 ? 2 : 0;
          }
        } else if (bookCount == 4) {
          // Complete 2x2 grid: retain the existing column movement.
          selectorIndex = selectorIndex < 2 ? selectorIndex + 2 : selectorIndex - 2;
        }

        requestUpdate();
        return;
      }
    }
  }

  if (SETTINGS.uiTheme == CrossPointSettings::UI_THEME::SOLUM) {
    const int bookCount = static_cast<int>(recentBooks.size());

    // Solum uses the same logical front-button roles as Quartum:
    // Browse / Read / Prev / Next.
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      activityManager.goToBrowseMenu();
      return;
    }

    if (mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, 700)) {
      switchTheme(MappedInputManager::Button::Confirm);
      return;
    }

    if (bookCount > 0) {
      if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
        selectorIndex = std::clamp(selectorIndex, 0, bookCount - 1);
        onSelectBook(recentBooks[selectorIndex].path);
        return;
      }

      if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
        selectorIndex = (selectorIndex - 1 + bookCount) % bookCount;
        coverRendered = false;
        coverBufferStored = false;
        recentsLoaded = false;
        requestUpdate();
        return;
      }

      if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
        selectorIndex = (selectorIndex + 1) % bookCount;
        coverRendered = false;
        coverBufferStored = false;
        recentsLoaded = false;
        requestUpdate();
        return;
      }
    }
  }

  if (SETTINGS.uiTheme != CrossPointSettings::UI_THEME::SOLUM &&
      SETTINGS.uiTheme != CrossPointSettings::UI_THEME::QUARTUM &&
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (!recentBooks.empty()) {
      onSelectBook(recentBooks[0].path);
      return;
    }
  }

  const int coverColumnCount = std::max(1, metrics.homeRecentBooksCount);
  const int recentCount = std::min(static_cast<int>(recentBooks.size()), coverColumnCount);
  const int coverColumnWidth = (renderer.getScreenWidth() - 2 * metrics.contentSidePadding) / coverColumnCount;
  const int menuTop = metrics.homeTopPadding + metrics.homeCoverTileHeight + metrics.homeMenuTopOffset;
  const int renderedMenuSelection =
      metrics.homeContinueReadingInMenu ? selectorIndex : selectorIndex - recentBooks.size();
  const int renderedMenuCount =
      menuCount - (metrics.homeContinueReadingInMenu ? 0 : static_cast<int>(recentBooks.size()));
  if (SETTINGS.uiTheme != CrossPointSettings::UI_THEME::SOLUM &&
      SETTINGS.uiTheme != CrossPointSettings::UI_THEME::QUARTUM &&
      mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    activateSelection();
  }
}

void HomeActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  // Generate missing cover thumbnails before drawing the first home frame.
  // This prevents a newly indexed book from showing an incomplete cover
  // until the user leaves and returns to Home.
  if (!recentsLoaded && !recentsLoading) {
    recentsLoading = true;
    loadRecentCovers(metrics.homeCoverHeight);
  }

  // Drop whatever the loading popup (or the previous screen) left in the framebuffer before drawing Home.
  renderer.clearScreen();
  bool bufferRestored = coverBufferStored && restoreCoverBuffer();

  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.homeTopPadding - metrics.topPadding},
                 metrics.homeContinueReadingInMenu && !recentBooks.empty() ? recentBooks[0].title.c_str() : nullptr,
                 nullptr, false, true);  // the battery shows only on the home screen

  // Record the tile rect so storeCoverBuffer (called from the theme) knows
  // which sub-region of the framebuffer to snapshot. ~16 KB in Portrait
  // instead of the 48 KB full framebuffer the previous bind captured.
  coverRectX = 0;
  coverRectY = metrics.homeTopPadding;
  coverRectW = pageWidth;
  coverRectH = metrics.homeCoverTileHeight;

  GUI.drawRecentBookCover(renderer, Rect{0, metrics.homeTopPadding, pageWidth, metrics.homeCoverTileHeight},
                          recentBooks, selectorIndex, coverRendered, coverBufferStored, bufferRestored,
                          std::bind(&HomeActivity::storeCoverBuffer, this));

  if (SETTINGS.uiTheme != CrossPointSettings::UI_THEME::SOLUM &&
      SETTINGS.uiTheme != CrossPointSettings::UI_THEME::QUARTUM) {
    // Build menu items dynamically
    std::vector<const char*> menuItems = {tr(STR_BROWSE_FILES), tr(STR_MENU_RECENT_BOOKS), tr(STR_FILE_TRANSFER),
                                          tr(STR_SETTINGS_TITLE)};
    std::vector<UIIcon> menuIcons = {Folder, Recent, Transfer, Settings};

    if (metrics.homeContinueReadingInMenu && !recentBooks.empty()) {
      menuItems.insert(menuItems.begin(), tr(STR_CONTINUE_READING));
      menuIcons.insert(menuIcons.begin(), Book);
    }

    GUI.drawButtonMenu(
        renderer,
        Rect{0, metrics.homeTopPadding + metrics.homeCoverTileHeight + metrics.homeMenuTopOffset, pageWidth,
             pageHeight - (84 /* Home keeps the original header height */ + metrics.homeTopPadding +
                           metrics.verticalSpacing + metrics.homeMenuTopOffset + metrics.buttonHintsHeight)},
        static_cast<int>(menuItems.size()),
        metrics.homeContinueReadingInMenu ? selectorIndex : selectorIndex - recentBooks.size(),
        [&menuItems](int index) { return std::string(menuItems[index]); },
        [&menuIcons](int index) { return menuIcons[index]; });
  }

  const bool isCoverTheme = SETTINGS.uiTheme == CrossPointSettings::UI_THEME::SOLUM ||
                            SETTINGS.uiTheme == CrossPointSettings::UI_THEME::QUARTUM;
  const auto labels = isCoverTheme ? mappedInput.mapLabels("Menu", tr(STR_HOME_READ), "Prev", "Next")
                                   : mappedInput.mapLabels("Menu", "", "", tr(STR_HOME_READ));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  renderer.displayBuffer(cleanInitialRefresh && !firstRenderDone ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);

  if (!firstRenderDone) {
    firstRenderDone = true;
    requestUpdate();
  }
}

void HomeActivity::onSelectBook(const std::string& path) { activityManager.goToReader(path); }

void HomeActivity::onFileBrowserOpen() { activityManager.goToFileBrowser(); }

void HomeActivity::onRecentsOpen() { activityManager.goToRecentBooks(); }

// Hold Read: switch between Solum and Quartum, with a full refresh in between.
void HomeActivity::switchTheme(const MappedInputManager::Button heldButton) {
  // The release of the held button must not act in the other theme.
  mappedInput.suppressRelease(heldButton);

  const bool toQuartum = SETTINGS.uiTheme != CrossPointSettings::UI_THEME::QUARTUM;
  SETTINGS.uiTheme = toQuartum ? CrossPointSettings::UI_THEME::QUARTUM : CrossPointSettings::UI_THEME::SOLUM;
  SETTINGS.saveToFile();
  UITheme::getInstance().reload();

  {
    // Clear the old theme before applying the new one with a half refresh.
    RenderLock lock(*this);
    renderer.clearScreen();
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
  }

  onEnter();  // rebuild Home (covers, selection) for the new theme
}

void HomeActivity::onSettingsOpen() { activityManager.goToBrowseMenu(); }

void HomeActivity::onFileTransferOpen() { activityManager.goToFileTransfer(); }
