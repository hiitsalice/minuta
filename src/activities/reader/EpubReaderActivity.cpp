#include "EpubReaderActivity.h"

#include <Epub/Page.h>
#include <Epub/blocks/TextBlock.h>
#include <FontCacheManager.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <esp_system.h>

#include <algorithm>
#include <functional>
#include <iterator>
#include <limits>

#include "../../util/BookmarkFile.h"
#include "BookmarkEntry.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "DictionaryWordSelectActivity.h"
#include "EpubReaderChapterSelectionActivity.h"
#include "EpubReaderEndnotesActivity.h"
#include "EpubReaderHighlightsActivity.h"
#include "EpubReaderPercentSelectionActivity.h"
#include "EpubReaderUtils.h"
#include "HighlightWordSelectActivity.h"
#include "MappedInputManager.h"
#include "ProgressMapper.h"
#include "ReaderActivity.h"
#include "ReaderFontSizes.h"
#include "ReaderUtils.h"
#include "RecentBooksStore.h"
#include "SdCardFontSystem.h"
#include "activities/settings/ReaderDisplayActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/BookmarkUtil.h"
#include "util/ButtonNavigator.h"
#include "util/ScreenshotUtil.h"

namespace {
// X4 overlays require a half refresh after grayscale page rendering.
bool xteinkClassPanel() { return gpio.isXteinkDevice(); }

constexpr int PAGE_TURN_SECONDS[] = {1, 5, 10, 15, 20, 30, 60};
// After the bar is full it stays on screen this long before the page turns.
constexpr unsigned long AUTO_TURN_FULL_HOLD_MS = 500UL;
constexpr size_t initialBookmarkCacheCapacity = 16;
constexpr float bookmarkProgressEpsilon = 0.0001f;

int clampPercent(int percent) {
  if (percent < 0) {
    return 0;
  }
  if (percent > 100) {
    return 100;
  }
  return percent;
}

constexpr char READ_FOLDER[] = "/read";

bool isInReadFolder(const std::string& path) {
  constexpr size_t n = sizeof(READ_FOLDER) - 1;
  return path.size() > n && path.compare(0, n, READ_FOLDER) == 0 && path[n] == '/';
}

struct ProgressRange {
  float start;
  float end;
};

ProgressRange getPageProgressRange(const std::shared_ptr<Epub>& epub, const int spineIndex, const int page,
                                   const int pageCount) {
  if (pageCount <= 1) {
    return {epub->calculateProgress(spineIndex, 0.0f), epub->calculateProgress(spineIndex, 1.0f)};
  }

  const float step = 1.0f / static_cast<float>(pageCount - 1);
  const float anchor = std::clamp(static_cast<float>(page) * step, 0.0f, 1.0f);
  const float start = std::max(0.0f, anchor - (step * 0.5f));
  const float end = std::min(1.0f, anchor + (step * 0.5f));
  return {epub->calculateProgress(spineIndex, start), epub->calculateProgress(spineIndex, end)};
}

bool bookmarkMatchesProgress(const BookmarkEntry& bookmark, const int spineIndex, const int page, const int pageCount,
                             const ProgressRange& pageRange) {
  if (bookmark.computedSpineIndex == spineIndex && bookmark.computedChapterPageCount == pageCount &&
      bookmark.computedChapterProgress == page) {
    return true;
  }

  const float bookmarkProgress = std::clamp(bookmark.percentage, 0.0f, 1.0f);
  return bookmarkProgress + bookmarkProgressEpsilon >= pageRange.start &&
         bookmarkProgress - bookmarkProgressEpsilon <= pageRange.end;
}

std::string buildReadFolderDestination(const std::string& srcPath) {
  const size_t lastSlash = srcPath.rfind('/');
  const std::string filename = (lastSlash != std::string::npos) ? srcPath.substr(lastSlash + 1) : srcPath;

  Storage.mkdir(READ_FOLDER);
  std::string dstPath = std::string(READ_FOLDER) + "/" + filename;
  if (!Storage.exists(dstPath.c_str())) {
    return dstPath;
  }

  const size_t dotPos = filename.rfind('.');
  const std::string base = (dotPos != std::string::npos) ? filename.substr(0, dotPos) : filename;
  const std::string ext = (dotPos != std::string::npos) ? filename.substr(dotPos) : "";
  int suffix = 2;
  do {
    dstPath = std::string(READ_FOLDER) + "/" + base + " (" + std::to_string(suffix) + ")" + ext;
    suffix++;
  } while (Storage.exists(dstPath.c_str()) && suffix < 100);
  return dstPath;
}

void moveFinishedBookToReadFolder(const std::string& srcPath, const std::string& dstPath,
                                  const std::string& oldCachePath) {
  LOG_INF("ERS", "Moving finished epub: %s -> %s", srcPath.c_str(), dstPath.c_str());
  if (!Storage.rename(srcPath.c_str(), dstPath.c_str())) {
    LOG_ERR("ERS", "Failed to move finished book to '/Read' folder");
    return;
  }

  const std::string newCachePath = "/.crosspoint/epub_" + std::to_string(std::hash<std::string>{}(dstPath));
  if (!oldCachePath.empty() && Storage.exists(oldCachePath.c_str())) {
    if (!Storage.rename(oldCachePath.c_str(), newCachePath.c_str())) {
      LOG_ERR("ERS", "Failed to rename cache dir %s -> %s (non-fatal)", oldCachePath.c_str(), newCachePath.c_str());
    }
  }

  RECENT_BOOKS.updatePath(srcPath, dstPath, oldCachePath, newCachePath);
  if (APP_STATE.openEpubPath == srcPath) {
    APP_STATE.openEpubPath = dstPath;
    APP_STATE.saveToFile();
  }
}

}  // namespace

EpubReaderActivity::~EpubReaderActivity() {
  ImageBlock::setExtractor(nullptr, nullptr);
  // free the overlay's page snapshot if one is held

  if (footnoteDepth > 0 && epub) {
    const SavedPosition& origin = savedPositions[0];
    saveProgress(origin.spineIndex, origin.pageNumber, 0);
  }

  section.reset();
  if (pendingReadFolderMove && epub) {
    const std::string srcPath = epub->getPath();
    const std::string oldCachePath = epub->getCachePath();
    const std::string dstPath = buildReadFolderDestination(srcPath);
    epub.reset();
    moveFinishedBookToReadFolder(srcPath, dstPath, oldCachePath);
  } else {
    epub.reset();
  }
}

bool EpubReaderActivity::loadBook() {
  auto loadedEpub = makeUniqueNoThrow<Epub>(bookPath, "/.crosspoint");
  if (!loadedEpub) {
    LOG_ERR("ERS", "Failed to allocate EPUB object");
    return false;
  }

  const bool uncached = !Storage.exists((loadedEpub->getCachePath() + "/book.bin").c_str());
  if (uncached) {
    disableFastInitialRefresh();
    GUI.drawPopup(renderer, tr(STR_INDEXING), true);
  }

  bool loaded;
  {
    std::optional<GfxRenderer::FrameBufferLoan> loan;
    if (uncached) loan.emplace(renderer);
    loaded = loadedEpub->load(true, SETTINGS.embeddedStyle == 0);
  }
  if (!loaded) {
    LOG_ERR("ERS", "Failed to load EPUB");
    return false;
  }
  epub = std::move(loadedEpub);

  ImageBlock::clearSessionRenderFailures();
  ImageBlock::setExtractor(epub.get(), [](void* ctx, const char* src, const char* dest) {
    return static_cast<Epub*>(ctx)->extractItemToFile(src, dest);
  });

  epub->setupCacheDir();

  HalFile f;
  if (Storage.openFileForRead("ERS", epub->getCachePath() + "/progress.bin", f)) {
    uint8_t data[10];
    int dataSize = f.read(data, sizeof(data));
    if (dataSize == 4 || dataSize == 6 || dataSize == 10) {
      currentSpineIndex = data[0] + (data[1] << 8);
      nextPageNumber = data[2] + (data[3] << 8);
      if (nextPageNumber == UINT16_MAX) {
        LOG_DBG("ERS", "Ignoring stale last-page sentinel from progress cache");
        nextPageNumber = 0;
      }
      if (currentSpineIndex >= epub->getSpineItemsCount()) {
        LOG_DBG("ERS", "Book was previously finished; restarting from first page");
        currentSpineIndex = 0;
        nextPageNumber = 0;
      }
      cachedSpineIndex = currentSpineIndex;
      LOG_DBG("ERS", "Loaded cache: %d, %d", currentSpineIndex, nextPageNumber);
    }
    if (dataSize == 6) {
      cachedChapterTotalPageCount = data[4] + (data[5] << 8);
    } else if (dataSize == 10) {
      cachedChapterTotalPageCount = data[4] + (data[5] << 8);
      cachedVisibleTextOffset = static_cast<uint32_t>(data[6]) | (static_cast<uint32_t>(data[7]) << 8) |
                                (static_cast<uint32_t>(data[8]) << 16) | (static_cast<uint32_t>(data[9]) << 24);
    }
  }

  if (currentSpineIndex == 0) {
    int textSpineIndex = epub->getSpineIndexForTextReference();
    if (textSpineIndex != 0) {
      currentSpineIndex = textSpineIndex;
      cachedVisibleTextOffset.reset();
      LOG_DBG("ERS", "Opened for first time, navigating to text reference at index %d", textSpineIndex);
    }
  }

  loadCachedBookmarks();
  return true;
}

void EpubReaderActivity::onLongBackPress() { activityManager.goToBrowseMenu(); }

void EpubReaderActivity::openReaderMenu() {
  pendingManualTurn = 0;
  const int currentPage = section ? section->currentPage + 1 : nextPageNumber + 1;
  const int totalPages = section ? section->estimatedTotalPages() : cachedChapterTotalPageCount;
  float bookProgress = 0.0f;
  if (epub->getBookSize() > 0 && totalPages > 0) {
    const int page = section ? section->currentPage : nextPageNumber;
    const float chapterProgress = static_cast<float>(page) / static_cast<float>(totalPages);
    bookProgress = epub->calculateProgress(currentSpineIndex, chapterProgress) * 100.0f;
  }
  const int bookProgressPercent = clampPercent(static_cast<int>(bookProgress + 0.5f));
  startActivityForResult(
      std::make_unique<EpubReaderMenuActivity>(renderer, mappedInput, epub->getTitle(), currentPage, totalPages,
                                               bookProgressPercent, SETTINGS.orientation, !currentPageFootnotes.empty(),
                                               true, readerMenuCategoryExpanded, &readerMenuSelectedRow),
      [this](const ActivityResult& result) {
        const auto& menu = std::get<MenuResult>(result.data);
        if (SETTINGS.orientation != menu.orientation) {
          applyOrientation(menu.orientation);
        }
        toggleAutoPageTurn(menu.pageTurnOption);
        if (!result.isCancelled) {
          onReaderMenuConfirm(static_cast<EpubReaderMenuActivity::MenuAction>(menu.action));
        } else {
          resetReaderMenuState();
          chapterSelectionSelected = 0;
          chapterSelectionTop = 0;
        }
      });
}

bool EpubReaderActivity::buildTickHeapGate() {
  const size_t freeHeap = ESP.getFreeHeap();
  const size_t maxBlock = ESP.getMaxAllocHeap();
  buildHeapPaused = freeHeap < BACKGROUND_BUILD_MIN_FREE_HEAP || maxBlock < BACKGROUND_BUILD_MIN_MAX_ALLOC;
  return !buildHeapPaused;
}

void EpubReaderActivity::showBuildPopup(GfxRenderer& renderer, int& pagesUntilFullRefresh) {
  if (!buildPopupPending || !renderer.hasFrameBuffer()) return;
  GUI.drawPopup(renderer, tr(STR_INDEXING), true);
  pagesUntilFullRefresh = 1;
  buildPopupPending = false;
}

void EpubReaderActivity::openDictionaryWordSelect() {
  if (!section) {
    pendingWordSelect = PendingWordSelect::Dictionary;
    requestUpdate();
    return;
  }

  if (SETTINGS.dictionaryName[0] == '\0') {
    showDictionaryMessage = true;
    dictionaryMessageTime = millis();
    requestUpdate();
    return;
  }
  if (!section) return;
  auto page = section->loadPage(section->currentPage);
  if (!page) return;

  // The reader menu stays upright, so restore reader orientation before
  // calculating margins for the word-selection screen.
  ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);

  int orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft;
  readerMargins(orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft);

  startActivityForResult(std::make_unique<DictionaryWordSelectActivity>(renderer, mappedInput, std::move(page),
                                                                        orientedMarginLeft, orientedMarginTop),
                         [this](const ActivityResult&) {
                           fastRefreshOnce = true;  // back from the dictionary: never a half refresh
                           requestUpdate();
                         });
}

void EpubReaderActivity::openHighlightWordSelect() {
  if (!section) {
    pendingWordSelect = PendingWordSelect::Highlight;
    requestUpdate();
    return;
  }
  auto page = section->loadPage(section->currentPage);
  if (!page) return;

  // The reader menu stays upright, so restore reader orientation before
  // calculating margins for the word-selection screen.
  ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);

  int orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft;
  readerMargins(orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft);

  startActivityForResult(
      std::make_unique<HighlightWordSelectActivity>(renderer, mappedInput, std::move(page), orientedMarginLeft,
                                                    orientedMarginTop, static_cast<uint16_t>(currentSpineIndex)),
      [this](const ActivityResult& result) {
        if (!result.isCancelled && std::holds_alternative<HighlightResult>(result.data)) {
          auto highlight = std::get<HighlightResult>(result.data).highlight;
          const int currentPage = section ? section->currentPage : nextPageNumber;
          const int pageCount = section ? section->estimatedTotalPages() : cachedChapterTotalPageCount;
          const SavedProgressPosition progress = ProgressMapper::toSavedProgress(epub, getCurrentPosition());

          highlight.percentage = progress.percentage;
          highlight.computedChapterPageCount = static_cast<uint16_t>(std::max(0, pageCount));
          highlight.computedChapterProgress = static_cast<uint16_t>(std::max(0, currentPage));

          cachedHighlights.push_back(std::move(highlight));
          BookmarkFile::save(epub->getPath(), cachedBookmarks, cachedHighlights);
        }
        requestUpdate();
      });
}

void EpubReaderActivity::loop() {
  if (!epub) {
    finish();
    return;
  }

  if (showIndexFailedMessage) {
    if (millis() - indexFailedMessageTime >= ReaderUtils::POPUP_MESSAGE_DURATION_MS) {
      showIndexFailedMessage = false;
      requestUpdate();
    }
    return;
  }

  // Someone else turned the screen while this reader was stacked (the control
  // center's orientation tile). Reflow before the next render, or the page
  // would be drawn with a layout built for the previous frame size.
  if (appliedOrientation != SETTINGS.orientation) {
    applyOrientation(SETTINGS.orientation);
    requestUpdate();
    return;
  }

  constexpr unsigned long IDLE_PREWARM_DEBOUNCE_MS = 400;
  if (pendingWordSelect != PendingWordSelect::None && section && !section->isBuilding()) {
    const auto pending = pendingWordSelect;
    pendingWordSelect = PendingWordSelect::None;
    if (pending == PendingWordSelect::Dictionary) {
      openDictionaryWordSelect();
    } else {
      openHighlightWordSelect();
    }
    return;
  }

  if (section && !section->isBuilding() && !RenderLock::peek() && renderer.hasFrameBuffer() &&
      lastRenderCompleteMs != 0 && millis() - lastRenderCompleteMs > IDLE_PREWARM_DEBOUNCE_MS &&
      ESP.getFreeHeap() > RENDER_MIN_FREE_HEAP && ESP.getMaxAllocHeap() > BACKGROUND_BUILD_MIN_MAX_ALLOC &&
      (idlePrewarmSpine != currentSpineIndex || idlePrewarmPage != section->currentPage)) {
    RenderLock lock;
    if (section && !section->isBuilding() &&
        (idlePrewarmSpine != currentSpineIndex || idlePrewarmPage != section->currentPage)) {
      idlePrewarmSpine = currentSpineIndex;
      idlePrewarmPage = section->currentPage;
      const int nextPage = section->currentPage + 1;
      if (nextPage < static_cast<int>(section->pageCount)) {
        if (const auto p = section->loadPage(nextPage)) {
          if (auto* fcm = renderer.getFontCacheManager()) {
            const auto t0 = millis();
            auto scope = fcm->createPrewarmScope();
            p->render(renderer, SETTINGS.getReaderFontId(), 0, 0);
            scope.endScanAndPrewarm();
            LOG_DBG("ERS", "Idle prewarm: page %d in %lums", nextPage, millis() - t0);
          }
        }
      }
    }
  }

  if (section && !section->isBuilding() && section->isPartial() && !RenderLock::peek() && buildViewportWidth > 0 &&
      !partialRebuildStartFailed &&
      section->currentPage + PARTIAL_REBUILD_START_MARGIN >= static_cast<int>(section->pageCount)) {
    RenderLock lock;
    const ReaderRenderSpec buildSpec = SETTINGS.readerRenderSpec(buildViewportWidth, buildViewportHeight);
    if (!section->startBuild(buildSpec)) {
      partialRebuildStartFailed = true;
      LOG_ERR("ERS", "Failed to start deferred partial extension build");
    } else {
      LOG_DBG("ERS", "Reader near partial watermark (%d/%d), resuming extension build", section->currentPage,
              section->pageCount);
    }
  }

  if (section && section->isBuilding() && !RenderLock::peek() &&
      (section->isPartial() || static_cast<int>(section->pageCount) < section->currentPage + BUILD_WINDOW_AHEAD) &&
      buildTickHeapGate()) {
    RenderLock lock;
    if (section->isBuilding() && buildTickHeapGate()) {
      if (!section->buildSomeMore(BACKGROUND_BUILD_PAGES_PER_TICK)) {
        LOG_ERR("ERS", "Background section build failed");
        section.reset();
        requestUpdate();
      } else if (section->isBuildComplete() && applyDeferredReposition()) {
        requestUpdate();
      }
    }
  }

  const bool atEndOfBook = currentSpineIndex > 0 && currentSpineIndex >= epub->getSpineItemsCount();
  clearEndOfBookOptionsIfNeeded();

  if (SETTINGS.removeReadBooksFromRecents) {
    if (atEndOfBook && !recentsEntryRemoved) {
      recentsEntryRemoved = RECENT_BOOKS.removeByPath(epub->getPath());
    } else if (!atEndOfBook && recentsEntryRemoved) {
      RECENT_BOOKS.addBook(epub->getPath(), epub->getTitle(), epub->getAuthor(), epub->getThumbBmpPath());
      recentsEntryRemoved = false;
    }
  }

  if (atEndOfBook) {
    pendingReadFolderMove = SETTINGS.moveFinishedToReadFolder && !isInReadFolder(epub->getPath());
  } else {
    pendingReadFolderMove = false;
  }

  if (automaticPageTurnActive) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      // Change the state only while no render is running, so a redraw that is already under way can never
      // draw half of its frame in auto turn mode and half in normal mode.
      {
        RenderLock lock;
        automaticPageTurnActive = false;
        autoTurnPartRenderPending = false;
        fastRefreshOnce = false;
        pagesUntilFullRefresh = 1;  // makes the next render a half refresh (flash)
        forcedRefreshPending = true;
      }
      requestUpdate();
      return;
    }

    if (!section) {
      requestUpdate();
      return;
    }

    if (RenderLock::peek()) {
      // A render after a page turn restarts the page timer; a bar-only redraw must not.
      if (!autoTurnPartRenderPending) {
        lastPageTurnTime = millis();
      }
      return;
    }

    const unsigned long autoTurnElapsed = millis() - lastPageTurnTime;
    if (autoTurnElapsed >= pageTurnDuration + AUTO_TURN_FULL_HOLD_MS) {
      pageTurn(true);
      requestUpdate();
      return;
    }
    // Redraw the bar each time another part fills up.
    const int autoTurnPartsNow = std::min(static_cast<int>(autoTurnElapsed / autoTurnPartMs), autoTurnParts);
    if (autoTurnPartsNow != autoTurnDrawnParts) {
      autoTurnPartRenderPending = true;
      fastRefreshOnce = true;  // plain fast refresh, not counted toward the full-refresh schedule
      requestUpdate();
    } else {
      autoTurnPartRenderPending = false;
    }
  }

  if (showDictionaryMessage && (millis() - dictionaryMessageTime) >= ReaderUtils::POPUP_MESSAGE_DURATION_MS) {
    showDictionaryMessage = false;
    requestUpdate();
  }

  const bool confirmLongPressed =
      mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, ReaderUtils::BOOKMARK_HOLD_MS);
  const bool confirmReleased = mappedInput.wasReleased(MappedInputManager::Button::Confirm);
  if (!infoScreenShown) {
    // Hold SELECT runs the configurable Tool Shortcut. Left and Right
    // retain their normal page-turn and held chapter-skip behaviour.
    if (confirmLongPressed) {
      switch (SETTINGS.readerToolShortcut) {
        case CrossPointSettings::READER_TOOL_HIGHLIGHT:
          openHighlightWordSelect();
          break;
        case CrossPointSettings::READER_TOOL_SCREENSHOT: {
          {
            RenderLock lock;
            pendingScreenshot = true;
          }
          requestUpdate();
          break;
        }
        case CrossPointSettings::READER_TOOL_DICTIONARY:
        default:
          openDictionaryWordSelect();
          break;
      }
      return;
    }
  }

  if (footnoteDepth > 0 && mappedInput.wasReleased(MappedInputManager::Button::Back) &&
      mappedInput.getHeldTime() < ReaderUtils::GO_BACK_OR_HOME_MS) {
    restoreSavedPosition();
    return;
  }

  if (isAtEndOfBook()) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Left) ||
        mappedInput.wasReleased(MappedInputManager::Button::PageBack)) {
      onReturnFromEndOfBook();
      requestUpdate();
      return;
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      {
        RenderLock lock;
        if (epub) {
          section.reset();
          epub->clearCache();
          epub->setupCacheDir();
          if (!saveProgress(0, 0, 0)) {
            LOG_ERR("ERS", "Failed to reset finished-book progress");
          }
        }
      }
      onGoHome();
      return;
    }

    return;
  }

  if (handleBackNavigation()) {
    return;
  }

  if (confirmReleased && !infoScreenShown) {
    openReaderMenu();
  }

  constexpr unsigned long kMinManualTurnGapMs = 200;
  const bool turnGuardActive = RenderLock::peek() || (millis() - lastPageTurnTime) < kMinManualTurnGapMs;
  if (pendingManualTurn != 0 && !turnGuardActive) {
    if (!section) {
      pendingManualTurn = 0;
      return;
    }
    const bool forward = pendingManualTurn > 0;
    pendingManualTurn = 0;
    pageTurn(forward);
    requestUpdate();
    return;
  }

  auto [prevTriggered, nextTriggered] = ReaderUtils::detectPageTurn(mappedInput);
  if (!prevTriggered && !nextTriggered) {
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Power) &&
      mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    return;
  }

  const unsigned long heldMs = mappedInput.getHeldTime();
  const bool longPress = heldMs >= ReaderUtils::SKIP_HOLD_MS;
  if (longPress) {
    skipPages(nextTriggered ? 1 : -1);
    requestUpdate();
    return;
  }

  if (!section && !infoScreenIsPageLoadError) {
    requestUpdate();
    return;
  }

  if (turnGuardActive) {
    pendingManualTurn = prevTriggered ? -1 : 1;
    return;
  }

  if (prevTriggered) {
    pageTurn(false);
  } else {
    pageTurn(true);
  }
  requestUpdate();
}

void EpubReaderActivity::jumpToPercent(int percent) {
  if (!epub) return;
  const size_t bookSize = epub->getBookSize();
  if (bookSize == 0) return;

  percent = clampPercent(percent);

  size_t targetSize =
      (bookSize / 100) * static_cast<size_t>(percent) + (bookSize % 100) * static_cast<size_t>(percent) / 100;
  if (percent >= 100) targetSize = bookSize - 1;

  const int spineCount = epub->getSpineItemsCount();
  if (spineCount == 0) return;

  int targetSpineIndex = spineCount - 1;
  size_t prevCumulative = 0;

  for (int i = 0; i < spineCount; i++) {
    const size_t cumulative = epub->getCumulativeSpineItemSize(i);
    if (targetSize <= cumulative) {
      targetSpineIndex = i;
      prevCumulative = (i > 0) ? epub->getCumulativeSpineItemSize(i - 1) : 0;
      break;
    }
  }

  const size_t cumulative = epub->getCumulativeSpineItemSize(targetSpineIndex);
  const size_t spineSize = (cumulative > prevCumulative) ? (cumulative - prevCumulative) : 0;
  pendingSpineProgress =
      (spineSize == 0) ? 0.0f : static_cast<float>(targetSize - prevCumulative) / static_cast<float>(spineSize);
  pendingSpineProgress = std::clamp(pendingSpineProgress, 0.0f, 1.0f);

  {
    RenderLock lock;
    clearDeferredReposition();
    currentSpineIndex = targetSpineIndex;
    nextPageNumber = 0;
    pendingPercentJump = true;
    section.reset();
  }
  requestUpdate();
}

void EpubReaderActivity::resetReaderMenuState() {
  for (bool& expanded : readerMenuCategoryExpanded) {
    expanded = false;
  }
  readerMenuSelectedRow = 0;
  goToPercentBase = -1;
}

void EpubReaderActivity::onReaderMenuConfirm(EpubReaderMenuActivity::MenuAction action) {
  auto progressChangeResultHandler = [this](const ActivityResult& result) {
    loadCachedBookmarks();
    if (result.isCancelled) {
      openReaderMenu();
    } else {
      const auto& sync = std::get<ProgressChangeResult>(result.data);

      if (sync.hasVisibleTextOffset && sync.spineIndex >= 0 && sync.spineIndex < epub->getSpineItemsCount()) {
        RenderLock lock;
        clearDeferredReposition();
        if (section && currentSpineIndex == sync.spineIndex) {
          const auto page = section->getPageForVisibleTextOffset(sync.visibleTextOffset);
          section->currentPage = page.value_or(std::max(0, sync.page));
        } else {
          currentSpineIndex = sync.spineIndex;
          pendingOffsetJump = sync.visibleTextOffset;
          nextPageNumber = std::max(0, sync.page);
          section.reset();
        }
        resetReaderMenuState();
        requestUpdate();
        return;
      }

      int targetSpineIndex = sync.spineIndex;
      int targetPage = sync.page;
      const int activeTotalPages = section ? section->estimatedTotalPages() : 0;
      const bool cachedPageMatchesActiveSection = section && sync.totalPages > 0 &&
                                                  currentSpineIndex == sync.spineIndex && sync.page >= 0 &&
                                                  sync.page < sync.totalPages && activeTotalPages == sync.totalPages;

      if (!cachedPageMatchesActiveSection && sync.hasSavedProgress) {
        const int totalPages = section ? section->estimatedTotalPages() : cachedChapterTotalPageCount;
        CrossPointPosition fallback =
            ProgressMapper::toCrossPoint(epub, {sync.xpath, sync.percentage}, renderer, currentSpineIndex, totalPages);
        targetSpineIndex = fallback.spineIndex;
        targetPage = fallback.pageNumber;
      }

      RenderLock lock;
      clearDeferredReposition();

      if (currentSpineIndex != targetSpineIndex) {
        currentSpineIndex = targetSpineIndex;
        nextPageNumber = targetPage;
        section.reset();
      } else if (section && section->currentPage != targetPage) {
        const int clampedTargetPage = std::max(0, targetPage);
        section->currentPage = clampedTargetPage;
      } else if (!section) {
        nextPageNumber = targetPage;
      }
      resetReaderMenuState();
      requestUpdate();
    }
  };

  switch (action) {
    case EpubReaderMenuActivity::MenuAction::SELECT_CHAPTER: {
      // Release the section while the chapter list is up (mirrors the
      // TEXT_SETTINGS path): picking a chapter resets it anyway, and its
      // tens-of-KB footprint is the difference between the chapter list
      // holding its CJK glyph arena (RAM-only repaints) and re-reading
      // glyphs from SD on every row step. Cancel restores via the same
      // cached-position rebuild TEXT_SETTINGS uses.
      {
        RenderLock lock;
        if (section) {
          rememberCurrentContentOffset();
          cachedSpineIndex = currentSpineIndex;
          cachedChapterTotalPageCount = section->pageCount;
          nextPageNumber = section->currentPage;
        }
        section.reset();
      }
      startActivityForResult(std::make_unique<EpubReaderChapterSelectionActivity>(
                                 renderer, mappedInput, epub, chapterSelectionSelected, chapterSelectionTop),
                             [this](const ActivityResult& result) {
                               if (result.isCancelled) {
                                 openReaderMenu();
                                 return;
                               }
                               const auto& chapterResult = std::get<ChapterResult>(result.data);
                               RenderLock lock;
                               clearDeferredReposition();
                               currentSpineIndex = chapterResult.spineIndex;
                               resetReaderMenuState();
                               pendingAnchor = chapterResult.anchor;
                               nextPageNumber = 0;
                               section.reset();
                               requestUpdate();
                             });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::FOOTNOTES: {
      startActivityForResult(std::make_unique<EpubReaderEndnotesActivity>(renderer, mappedInput, currentPageFootnotes),
                             [this](const ActivityResult& result) {
                               if (result.isCancelled) {
                                 openReaderMenu();
                                 return;
                               }
                               const auto& footnoteResult = std::get<FootnoteResult>(result.data);
                               navigateToHref(footnoteResult.href, true);
                               resetReaderMenuState();
                               requestUpdate();
                             });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::TEXT_SETTINGS: {
      startActivityForResult(std::make_unique<ReaderDisplayActivity>(renderer, mappedInput),
                             [this](const ActivityResult&) {
                               {
                                 RenderLock lock;
                                 if (section) {
                                   rememberCurrentContentOffset();
                                   cachedSpineIndex = currentSpineIndex;
                                   cachedChapterTotalPageCount = section->pageCount;
                                   nextPageNumber = section->currentPage;
                                 }
                                 section.reset();
                               }
                               openReaderMenu();
                             });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::GO_TO_PERCENT: {
      // Work the percent out once, the first time Go To % is opened from the menu, and keep it
      // when coming back from this screen, so it never falls back to 0%.
      if (goToPercentBase < 0) {
        const int goToTotalPages = section ? section->estimatedTotalPages() : cachedChapterTotalPageCount;
        float bookProgress = 0.0f;
        if (epub && epub->getBookSize() > 0 && goToTotalPages > 0) {
          const int goToPage = section ? section->currentPage : nextPageNumber;
          const float chapterProgress = static_cast<float>(goToPage) / static_cast<float>(goToTotalPages);
          bookProgress = epub->calculateProgress(currentSpineIndex, chapterProgress) * 100.0f;
        }
        goToPercentBase = clampPercent(static_cast<int>(bookProgress + 0.5f));
      }
      const int initialPercent = goToPercentBase;
      startActivityForResult(
          std::make_unique<EpubReaderPercentSelectionActivity>(renderer, mappedInput, initialPercent),
          [this](const ActivityResult& result) {
            if (result.isCancelled) {
              openReaderMenu();
            } else {
              jumpToPercent(std::get<PercentResult>(result.data).percent);
              resetReaderMenuState();
            }
          });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::DICTIONARY: {
      requestUpdateAndWait();  // finish the reader render (after any orientation change) before the action reads the
                               // page
      resetReaderMenuState();
      openDictionaryWordSelect();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::HIGHLIGHT: {
      requestUpdateAndWait();  // finish the reader render (after any orientation change) before the action reads the
                               // page
      resetReaderMenuState();
      openHighlightWordSelect();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::GO_HOME: {
      resetReaderMenuState();
      onGoHome();
      return;
    }
    case EpubReaderMenuActivity::MenuAction::DELETE_CACHE: {
      {
        RenderLock lock;
        if (epub) {
          const int backupSpine = currentSpineIndex;
          const int backupPage = section ? section->currentPage : nextPageNumber;
          const int backupPageCount = section ? section->pageCount : cachedChapterTotalPageCount;
          section.reset();
          epub->clearCache();
          epub->setupCacheDir();
          if (!saveProgress(backupSpine, backupPage, backupPageCount)) {
            LOG_ERR("ERS", "Failed to save progress before cache clear");
          }
        }
      }
      resetReaderMenuState();
      onGoHome();
      return;
    }
    case EpubReaderMenuActivity::MenuAction::SCREENSHOT: {
      {
        RenderLock lock;
        pendingScreenshot = true;
      }
      resetReaderMenuState();
      requestUpdate();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::BOOKMARKS: {
      startActivityForResult(
          std::make_unique<EpubReaderHighlightsActivity>(renderer, mappedInput, epub, epub->getPath()),
          progressChangeResultHandler);
      break;
    }
  }
}

void EpubReaderActivity::applyInitialOrientation() {
  ReaderActivity::applyInitialOrientation();
  appliedOrientation = SETTINGS.orientation;
}

void EpubReaderActivity::applyOrientation(const uint8_t orientation) {
  // Also runs when SETTINGS already holds the new value but this layout was
  // built for the old one — that is what an external change looks like here.
  if (SETTINGS.orientation == orientation && appliedOrientation == orientation) {
    return;
  }

  RenderLock lock(*this);
  if (section) {
    rememberCurrentContentOffset();
    cachedSpineIndex = currentSpineIndex;
    cachedChapterTotalPageCount = section->pageCount;
    nextPageNumber = section->currentPage;
  }

  if (SETTINGS.orientation != orientation) {
    SETTINGS.orientation = orientation;
    SETTINGS.saveToFile();
  }
  ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);
  appliedOrientation = orientation;
  section.reset();
}

uint8_t EpubReaderActivity::currentLayoutKey() const {
  return (SETTINGS.statusBarEnabled || automaticPageTurnActive) ? 1 : 0;
}

// Text area: exactly the screen margin from the top and bottom edges (720px of 800 at the default margin).
// The status bar, or the auto turn bar while it runs, takes its band at the bottom; the top never moves.
void EpubReaderActivity::readerMargins(int& top, int& right, int& bottom, int& left) const {
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  left += SETTINGS.screenMargin;
  right += SETTINGS.screenMargin;
  top = SETTINGS.screenMargin;
  bottom = SETTINGS.screenMargin +
           ((SETTINGS.statusBarEnabled || automaticPageTurnActive) ? UITheme::getReservedStatusBarHeight() : 0);

  // Fit the text area to whole lines, changing the margins as little as possible:
  //  - if one more line fits by squeezing the bottom margin a little (by up to half the Screen Margin),
  //    squeeze it,
  //  - otherwise share the left-over space evenly between the top and the bottom.
  const int lineAdvance =
      std::max(1, renderer.getLineHeight(SETTINGS.getReaderFontId(), SETTINGS.getReaderLineCompression()));
  const int leftover = (renderer.getScreenHeight() - top - bottom) % lineAdvance;
  const int deficit = lineAdvance - leftover;
  const int slack = SETTINGS.screenMargin / 2;
  if (leftover != 0) {
    if (deficit <= slack) {
      bottom -= deficit;
    } else {
      top += leftover / 2;
      bottom += leftover - leftover / 2;
    }
  }
}

void EpubReaderActivity::toggleAutoPageTurn(const uint8_t selectedPageTurnOption) {
  if (selectedPageTurnOption == 0 || selectedPageTurnOption >= std::size(PAGE_TURN_SECONDS)) {
    automaticPageTurnActive = false;
    return;
  }

  lastPageTurnTime = millis();
  pageTurnDuration = 1000UL * PAGE_TURN_SECONDS[selectedPageTurnOption];
  // 60s: ten parts, everything else: five.
  const int turnSeconds = PAGE_TURN_SECONDS[selectedPageTurnOption];
  autoTurnParts = turnSeconds == 60 ? 10 : 5;
  autoTurnPartMs = 1000UL * turnSeconds / autoTurnParts;
  autoTurnDrawnParts = 0;
  automaticPageTurnActive = true;

  const uint8_t statusBarHeight = UITheme::getInstance().getStatusBarHeight();
  if (statusBarHeight == 0 || statusBarHeight == UITheme::getInstance().getProgressBarHeight()) {
    RenderLock lock;
    if (section) {
      rememberCurrentContentOffset();
      cachedSpineIndex = currentSpineIndex;
      cachedChapterTotalPageCount = section->pageCount;
      nextPageNumber = section->currentPage;
    }
    section.reset();
  }
}

bool EpubReaderActivity::pageTurn(bool isForwardTurn) {
  if (!section) {
    // Page load error: the section was dropped, so Prev/Next step between chapters.
    if (!infoScreenIsPageLoadError) return false;
    RenderLock lock;
    if (isForwardTurn && !infoScreenBlocksNext) {
      nextPageNumber = 0;
      currentSpineIndex++;
      lastPageTurnTime = millis();
      return true;
    }
    if (!isForwardTurn && !infoScreenBlocksPrev) {
      nextPageNumber = 0;
      pendingPageJump = std::numeric_limits<uint16_t>::max();
      currentSpineIndex--;
      lastPageTurnTime = millis();
      return true;
    }
    return false;
  }
  if (isForwardTurn && infoScreenBlocksNext) return false;
  if (!isForwardTurn && infoScreenBlocksPrev) return false;
  {
    RenderLock lock;
    clearDeferredReposition();
  }
  if (isForwardTurn) {
    if (section->currentPage < section->pageCount - 1 || section->isBuilding()) {
      section->currentPage++;
      lastPageTurnTime = millis();
      return true;
    } else if (currentSpineIndex + 1 < epub->getSpineItemsCount()) {
      RenderLock lock;
      nextPageNumber = 0;
      currentSpineIndex++;
      section.reset();
      lastPageTurnTime = millis();
      return true;
    } else {
      currentSpineIndex = epub->getSpineItemsCount();
      lastPageTurnTime = millis();
      return true;
    }
  } else {
    if (section->currentPage > 0) {
      section->currentPage--;
      lastPageTurnTime = millis();
      return true;
    } else if (currentSpineIndex > 0) {
      RenderLock lock;
      nextPageNumber = 0;
      pendingPageJump = std::numeric_limits<uint16_t>::max();
      currentSpineIndex--;
      section.reset();
      lastPageTurnTime = millis();
      return true;
    }
  }
  return false;
}

bool EpubReaderActivity::skipPages(int amount) {
  if (!section) return false;
  if (amount > 0 && infoScreenBlocksNext) return false;
  if (amount <= 0 && infoScreenBlocksPrev) return false;

  // Several chapters can share one file: these are the anchors of the TOC entries pointing into a file.
  const auto chapterAnchors = [this](const int spineIndex) {
    std::vector<std::string> anchors;
    for (int i = 0; i < epub->getTocItemsCount(); i++) {
      const auto entry = epub->getTocItem(i);
      if (entry.spineIndex == spineIndex && !entry.anchor.empty()) {
        anchors.push_back(entry.anchor);
      }
    }
    return anchors;
  };
  if (amount > 0) {
    // Next chapter inside this file, when the file holds more than one.
    for (const auto& anchor : chapterAnchors(currentSpineIndex)) {
      const auto page = section->findAnchor(anchor);
      if (!page) {
        if (section->isBuilding()) {  // not laid out yet, so it lies further on
          RenderLock lock;
          pendingAnchor = anchor;
          nextPageNumber = 0;
          section.reset();
          return true;
        }
        continue;
      }
      if (*page > section->currentPage) {
        section->currentPage = *page;
        return true;
      }
    }
  } else {
    // Previous chapter inside this file: the closest chapter start before the current page.
    int target = -1;
    for (const auto& anchor : chapterAnchors(currentSpineIndex)) {
      const auto page = section->findAnchor(anchor);
      if (page && (*page < section->currentPage) && (static_cast<int>(*page) > target)) {
        target = *page;
      }
    }
    if (target >= 0) {
      section->currentPage = target;
      return true;
    }
  }
  if (amount > 0) {
    RenderLock lock;
    nextPageNumber = 0;
    currentSpineIndex++;
    section.reset();
    return true;
  } else {
    if (section->currentPage > 0) {
      section->currentPage = 0;
      return true;
    } else if (currentSpineIndex > 0) {
      RenderLock lock;
      nextPageNumber = 0;
      currentSpineIndex--;
      const auto previousAnchors = chapterAnchors(currentSpineIndex);
      if (!previousAnchors.empty()) {
        pendingAnchor = previousAnchors.back();  // land on the last chapter of that file
      }
      section.reset();
      return true;
    }
  }
  return false;
}

bool EpubReaderActivity::isAtEndOfBook() const { return epub && currentSpineIndex >= epub->getSpineItemsCount(); }

void EpubReaderActivity::onReturnFromEndOfBook() {
  if (epub && epub->getSpineItemsCount() > 0) {
    currentSpineIndex = epub->getSpineItemsCount() - 1;
    nextPageNumber = 0;
    pendingPageJump = std::numeric_limits<uint16_t>::max();
  }
}

bool EpubReaderActivity::skipLoopDelay() {
  return section && section->isBuilding() && !buildHeapPaused &&
         (section->isPartial() || static_cast<int>(section->pageCount) < section->currentPage + BUILD_WINDOW_AHEAD);
}

void EpubReaderActivity::renderBook() {
  if (!epub) return;

  if (showIndexFailedMessage) {
    renderer.clearScreen();
    GUI.drawPopup(renderer, tr(STR_INDEX_FAILED));
    return;
  }

#ifdef SIMULATOR
  // These two fixtures deliberately enter the real reader error-screen paths.
  // The hooks are absent from every hardware firmware build.
  const auto& testBookTitle = epub->getTitle();
  const bool simulateOutOfBounds = testBookTitle == "Minuta Test - Out of Bounds";
  const bool simulatePageLoadError = testBookTitle == "Minuta Test - Page Load Error";
#endif

  const auto showBuildError = [this]() {
    renderer.clearScreen();
    showIndexFailedMessage = true;
    indexFailedMessageTime = millis();
    GUI.drawPopup(renderer, tr(STR_INDEX_FAILED));
    automaticPageTurnActive = false;
  };

  if (currentSpineIndex < 0) currentSpineIndex = 0;
  if (currentSpineIndex > epub->getSpineItemsCount()) currentSpineIndex = epub->getSpineItemsCount();

  if (currentSpineIndex == epub->getSpineItemsCount()) {
    return;
  }

  int orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft;
  // The text area changes size while auto turn runs or when the status bar is on: lay the chapter out again.
  const uint8_t layoutKey = currentLayoutKey();
  if (section && layoutKey != sectionLayoutKey) {
    rememberCurrentContentOffset();
    cachedSpineIndex = currentSpineIndex;
    cachedChapterTotalPageCount = section->pageCount;
    nextPageNumber = section->currentPage;
    section.reset();
  }
  sectionLayoutKey = layoutKey;

  readerMargins(orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft);

  const uint16_t viewportWidth = renderer.getScreenWidth() - orientedMarginLeft - orientedMarginRight;
  const uint16_t viewportHeight = renderer.getScreenHeight() - orientedMarginTop - orientedMarginBottom;
  buildViewportWidth = viewportWidth;
  buildViewportHeight = viewportHeight;

  const ReaderRenderSpec renderSpec = SETTINGS.readerRenderSpec(viewportWidth, viewportHeight);

  if (!section) {
    const auto filepath = epub->getSpineItem(currentSpineIndex).href;
    LOG_DBG("ERS", "Loading file: %s, index: %d", filepath.c_str(), currentSpineIndex);
    section = std::unique_ptr<Section>(new Section(epub, currentSpineIndex, renderer));
    ++sectionGeneration;
    partialRebuildStartFailed = false;

    const bool cacheLoaded = section->loadSectionFile(renderSpec);
    if (cacheLoaded) {
      cachedChapterTotalPageCount = 0;
      cachedVisibleTextOffset.reset();
    }
    const bool cacheComplete = cacheLoaded && !section->isPartial();
    const bool explicitOffsetJump = pendingOffsetJump.has_value();
    const std::optional<uint32_t> offsetJump =
        explicitOffsetJump ? pendingOffsetJump
        : (pendingPageJump.has_value() || !pendingAnchor.empty() || currentSpineIndex != cachedSpineIndex)
            ? std::nullopt
            : cachedVisibleTextOffset;
    if (!cacheComplete) {
      if (section->isPartial()) {
        LOG_DBG("ERS", "Partial cache found (%d pages), resuming build...", section->pageCount);
      } else {
        LOG_DBG("ERS", "Cache not found, building...");
      }

      const bool needsFullBuild = pendingPercentJump;
      if (needsFullBuild) {
        GUI.drawPopup(renderer, tr(STR_INDEXING), true);
        pagesUntilFullRefresh = 1;
        const auto popupFn = [this]() {
          if (renderer.hasFrameBuffer()) GUI.drawPopup(renderer, tr(STR_INDEXING), true);
        };
        GfxRenderer::FrameBufferLoan loan(renderer);
        if (!section->createSectionFile(renderSpec, popupFn)) {
          LOG_ERR("ERS", "Failed to persist page data to SD");
          section.reset();
          loan.end();
          showBuildError();
          return;
        }
        loan.end();
      } else {
        const int target = pendingPageJump.has_value() ? *pendingPageJump : (nextPageNumber < 0 ? 0 : nextPageNumber);
        const bool anchorJump = !pendingAnchor.empty();

        if (section->isPartial() &&
            (anchorJump ? section->getPageForAnchor(pendingAnchor).has_value()
                        : target + PARTIAL_REBUILD_START_MARGIN < static_cast<int>(section->pageCount))) {
          LOG_DBG("ERS", "Partial covers target %d of %d; deferring extension build", target, section->pageCount);
        } else {
          const size_t spineBytes =
              epub->getCumulativeSpineItemSize(currentSpineIndex) -
              (currentSpineIndex > 0 ? epub->getCumulativeSpineItemSize(currentSpineIndex - 1) : 0);
          const bool willInflate = !section->hasHtmlCache();
          bool showPopup;
          if (anchorJump) {
            showPopup = !section->findAnchor(pendingAnchor).has_value() && spineBytes > BUILD_POPUP_BYTE_THRESHOLD;
          } else {
            const bool targetAvailable = target < static_cast<int>(section->pageCount);
            showPopup = !targetAvailable && ((spineBytes > BUILD_POPUP_BYTE_THRESHOLD && willInflate) ||
                                             target > BUILD_POPUP_PAGE_THRESHOLD);
          }
          if (showPopup) {
            GUI.drawPopup(renderer, tr(STR_INDEXING), true);
            pagesUntilFullRefresh = 1;
          }
          buildPopupPending = !showPopup;
          const unsigned long buildStartMs = millis();
          bool started;
          {
            GfxRenderer::FrameBufferLoan loan(renderer);
            started = section->startBuild(renderSpec, [this] { showBuildPopup(renderer, pagesUntilFullRefresh); });
          }
          if (!started) {
            LOG_ERR("ERS", "Failed to start section build");
            section.reset();
            buildPopupPending = false;
            showBuildError();
            return;
          }
          while (!section->isBuildComplete() &&
                 (anchorJump               ? !section->findAnchor(pendingAnchor)
                  : offsetJump.has_value() ? !section->buildReachedVisibleTextOffset(*offsetJump)
                                           : static_cast<int>(section->pageCount) <= target)) {
            if (buildPopupPending && millis() - buildStartMs >= BUILD_POPUP_DEADLINE_MS) {
              showBuildPopup(renderer, pagesUntilFullRefresh);
            }
            if (!section->buildSomeMore(BUILD_PAGES_PER_CHUNK)) {
              LOG_ERR("ERS", "Failed during incremental section build");
              section.reset();
              buildPopupPending = false;
              showBuildError();
              return;
            }
          }
          buildPopupPending = false;
        }
      }
    } else {
      LOG_DBG("ERS", "Cache found, skipping build...");
    }

    if (pendingPageJump.has_value()) {
      section->currentPage = *pendingPageJump;
      pendingPageJump.reset();
    } else {
      section->currentPage = nextPageNumber;
      if (section->currentPage < 0) section->currentPage = 0;
    }

    if (offsetJump.has_value()) {
      if (const auto offsetPage = section->getPageForVisibleTextOffset(*offsetJump)) {
        section->currentPage = *offsetPage;
        clearDeferredReposition();
      }
    }
    if (explicitOffsetJump) {
      clearDeferredReposition();
    }
    pendingOffsetJump.reset();

    if (!pendingAnchor.empty()) {
      const auto page = section->findAnchor(pendingAnchor);
      if (page) {
        section->currentPage = *page;
        LOG_DBG("ERS", "Resolved anchor '%s' to page %d", pendingAnchor.c_str(), *page);
      }
      pendingAnchor.clear();
    }

    if (pendingPercentJump && section->pageCount > 0) {
      int newPage = static_cast<int>(pendingSpineProgress * static_cast<float>(section->pageCount));
      if (newPage >= section->pageCount) newPage = section->pageCount - 1;
      section->currentPage = newPage;
      pendingPercentJump = false;
    }
  }

  if (section->isPartial() && section->currentPage >= static_cast<int>(section->pageCount)) {
    GUI.drawPopup(renderer, tr(STR_INDEXING), true);
    pagesUntilFullRefresh = 1;
  }
  while (section->isPartial() && section->currentPage >= static_cast<int>(section->pageCount)) {
    if (!section->isBuilding() && !section->startBuild(renderSpec)) {
      LOG_ERR("ERS", "Failed to start partial extension build");
      section.reset();
      showBuildError();
      return;
    }
    while (!section->isBuildComplete() && section->currentPage >= static_cast<int>(section->pageCount)) {
      if (!section->buildSomeMore(BUILD_PAGES_PER_CHUNK)) {
        LOG_ERR("ERS", "Failed during incremental section build");
        section.reset();
        showBuildError();
        return;
      }
    }
  }
  if (section->isBuilding()) {
    while (!section->isBuildComplete() && section->currentPage >= static_cast<int>(section->pageCount)) {
      if (!section->buildSomeMore(BUILD_PAGES_PER_CHUNK)) {
        LOG_ERR("ERS", "Failed during incremental section build");
        section.reset();
        showBuildError();
        return;
      }
    }
  }

  if (!section->isBuilding() && section->pageCount > 0 &&
      section->currentPage >= static_cast<int>(section->pageCount)) {
    section->currentPage = section->pageCount - 1;
  }

  applyDeferredReposition();

#ifdef SIMULATOR
  // The normal reader clamps stale saved positions before rendering. Inject
  // the invalid index afterwards so this fixture can exercise the otherwise
  // difficult-to-reach out-of-bounds screen.
  if (simulateOutOfBounds && section->pageCount > 0) {
    section->currentPage = section->pageCount;
  }
#endif

  renderer.clearScreen();

  infoScreenBlocksPrev = false;
  infoScreenBlocksNext = false;
  infoScreenIsPageLoadError = false;
  infoScreenShown = false;

  bool chapterIsEmpty = section->pageCount == 0;
  if (!chapterIsEmpty && !section->isBuilding() && section->pageCount == 1) {
    // The builder keeps one blank page for an empty chapter; treat it as empty.
    const auto probe = section->loadPage(0);
    chapterIsEmpty = probe && probe->elements.empty();
  }

  if (chapterIsEmpty) {
    LOG_DBG("ERS", "No pages to render");
    {
      const auto& emptyMetrics = UITheme::getInstance().getMetrics();
      GUI.drawHeader(renderer,
                     Rect{0, emptyMetrics.topPadding - 6, renderer.getScreenWidth(), emptyMetrics.headerHeight},
                     epub->getTitle().c_str());
    }
    const bool isEmptyBook = epub->getSpineItemsCount() <= 1;
    renderer.drawCenteredText(UI_10_FONT_ID, 400, (isEmptyBook ? "Empty book" : tr(STR_EMPTY_CHAPTER)), true,
                              EpdFontFamily::REGULAR);
    const bool noPrev = isEmptyBook || currentSpineIndex <= 0;
    const bool noNext = isEmptyBook || currentSpineIndex + 1 >= static_cast<int>(epub->getSpineItemsCount());
    {
      // Info screen: only Back, plus Prev/Next where a neighbouring chapter exists.
      const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", noPrev ? "" : "Prev", noNext ? "" : "Next");
      GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    }
    infoScreenShown = true;
    infoScreenBlocksPrev = noPrev;
    infoScreenBlocksNext = noNext;
    pagesUntilFullRefresh = 1;
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    automaticPageTurnActive = false;
    return;
  }

  if (section->currentPage < 0 || section->currentPage >= section->pageCount) {
    LOG_DBG("ERS", "Page out of bounds: %d (max %d)", section->currentPage, section->pageCount);
    {
      const auto& errorMetrics = UITheme::getInstance().getMetrics();
      GUI.drawHeader(renderer,
                     Rect{0, errorMetrics.topPadding - 6, renderer.getScreenWidth(), errorMetrics.headerHeight},
                     epub->getTitle().c_str());
    }
    renderer.drawCenteredText(UI_10_FONT_ID, 400, tr(STR_OUT_OF_BOUNDS), true, EpdFontFamily::REGULAR);
    const bool noPrev = section->currentPage <= 0 && currentSpineIndex <= 0;
    const bool noNext = currentSpineIndex + 1 >= static_cast<int>(epub->getSpineItemsCount());
    {
      // Info screen: only Back, plus Prev/Next where a neighbouring chapter exists.
      const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", noPrev ? "" : "Prev", noNext ? "" : "Next");
      GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    }
    infoScreenShown = true;
    infoScreenBlocksPrev = noPrev;
    infoScreenBlocksNext = noNext;
    pagesUntilFullRefresh = 1;
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    automaticPageTurnActive = false;
    return;
  }

  updateBookmarkFlag();

  {
#ifdef SIMULATOR
    auto p = simulatePageLoadError ? std::unique_ptr<Page>{} : section->loadPage(section->currentPage);
#else
    auto p = section->loadPage(section->currentPage);
#endif
    if (!p) {
      LOG_ERR("ERS", "Failed to load page from SD - clearing section cache");
      automaticPageTurnActive = false;
      const bool giveUp = ++pageLoadRetryCount > MAX_PAGE_LOAD_RETRIES;
      section->abandonBuild();
      section->clearCache();
      section.reset();
      if (giveUp) {
        LOG_ERR("ERS", "Page load retry limit reached, aborting");
        pageLoadRetryCount = 0;
        renderer.clearScreen();
        {
          const auto& errorMetrics = UITheme::getInstance().getMetrics();
          GUI.drawHeader(renderer,
                         Rect{0, errorMetrics.topPadding - 6, renderer.getScreenWidth(), errorMetrics.headerHeight},
                         epub->getTitle().c_str());
        }
        renderer.drawCenteredText(UI_10_FONT_ID, 400, tr(STR_PAGE_LOAD_ERROR), true, EpdFontFamily::REGULAR);
        const bool noPrev = currentSpineIndex <= 0;
        const bool noNext = currentSpineIndex + 1 >= static_cast<int>(epub->getSpineItemsCount());
        {
          // Info screen: only Back, plus Prev/Next where a neighbouring chapter exists.
          const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", noPrev ? "" : "Prev", noNext ? "" : "Next");
          GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
        }
        infoScreenShown = true;
        infoScreenBlocksPrev = noPrev;
        infoScreenBlocksNext = noNext;
        infoScreenIsPageLoadError = true;
        pagesUntilFullRefresh = 1;
        renderer.displayBuffer(HalDisplay::HALF_REFRESH);
        return;
      }
      requestUpdate();
      return;
    }
    pageLoadRetryCount = 0;

    currentPageVisibleOffset = p->visibleTextOffset;
    currentPageFootnotes = std::move(p->footnotes);

    const auto start = millis();
    renderContents(std::move(p), orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft);
    LOG_DBG("ERS", "Rendered page in %dms", millis() - start);
    lastRenderCompleteMs = millis();
  }

  if (currentSpineIndex != lastSavedSpineIndex || section->currentPage != lastSavedPage ||
      section->pageCount != lastSavedPageCount) {
    if (saveProgress(currentSpineIndex, section->currentPage, section->estimatedTotalPages())) {
      lastSavedSpineIndex = currentSpineIndex;
      lastSavedPage = section->currentPage;
      lastSavedPageCount = section->estimatedTotalPages();
    }
  }

  if (pendingScreenshot) {
    pendingScreenshot = false;
    ScreenshotUtil::takeScreenshot(renderer);
  }

  if (showDictionaryMessage) {
    GUI.drawPopup(renderer, tr(STR_DICT_NO_DICT_SET), true);
  }
}

void EpubReaderActivity::onEndOfBookRendered() { automaticPageTurnActive = false; }

bool EpubReaderActivity::applyDeferredReposition() {
  if ((!cachedVisibleTextOffset.has_value() && cachedChapterTotalPageCount == 0) || !section || section->isBuilding()) {
    return false;
  }
  bool changed = false;
  if (currentSpineIndex == cachedSpineIndex) {
    int newPage = section->currentPage;
    bool mappedOffset = false;
    if (cachedVisibleTextOffset.has_value()) {
      if (const auto offsetPage = section->getPageForVisibleTextOffset(*cachedVisibleTextOffset)) {
        newPage = *offsetPage;
        mappedOffset = true;
      }
    }
    if (!mappedOffset && cachedChapterTotalPageCount > 0 && section->pageCount != cachedChapterTotalPageCount) {
      const float progress = static_cast<float>(section->currentPage) / static_cast<float>(cachedChapterTotalPageCount);
      newPage = static_cast<int>(progress * static_cast<float>(section->pageCount));
    }
    if (newPage < 0) newPage = 0;
    if (section->pageCount > 0 && newPage >= static_cast<int>(section->pageCount)) {
      newPage = section->pageCount - 1;
    }
    if (newPage != section->currentPage) {
      section->currentPage = newPage;
      changed = true;
    }
  }
  clearDeferredReposition();
  return changed;
}

void EpubReaderActivity::clearDeferredReposition() {
  cachedChapterTotalPageCount = 0;
  cachedVisibleTextOffset.reset();
}

bool EpubReaderActivity::saveProgress(int spineIndex, int currentPage, int pageCount) {
  std::optional<uint32_t> offset;
  if (section && spineIndex == currentSpineIndex && currentPage >= 0 && currentPage < section->pageCount) {
    offset = (currentPage == section->currentPage && currentPageVisibleOffset.has_value())
                 ? currentPageVisibleOffset
                 : section->getVisibleTextOffsetForPage(static_cast<uint16_t>(currentPage));
  }
  return EpubReaderUtils::saveProgress(*epub, spineIndex, currentPage, pageCount, offset);
}

void EpubReaderActivity::rememberCurrentContentOffset() {
  cachedVisibleTextOffset.reset();
  if (section && section->currentPage >= 0 && section->currentPage < section->pageCount) {
    cachedVisibleTextOffset = section->getVisibleTextOffsetForPage(static_cast<uint16_t>(section->currentPage));
  }
}

void EpubReaderActivity::renderContents(std::unique_ptr<Page> page, const int orientedMarginTop,
                                        const int orientedMarginRight, const int orientedMarginBottom,
                                        const int orientedMarginLeft) {
  const auto t0 = millis();
  const int fontId = SETTINGS.getReaderFontId();

  struct PxcSlotGuard {
    ~PxcSlotGuard() { ImageBlock::releaseRenderCache(); }
  } pxcSlotGuard;

  auto* fcm = renderer.getFontCacheManager();
  auto scope = fcm->createPrewarmScope();

  std::vector<HighlightEntry> pageHighlights;
  for (const auto& highlight : cachedHighlights) {
    if (highlight.spineIndex == static_cast<uint16_t>(currentSpineIndex) &&
        highlight.startVisibleTextOffset < page->visibleTextEndOffset &&
        highlight.endVisibleTextOffset > page->visibleTextOffset) {
      pageHighlights.push_back(highlight);
    }
  }

  const bool hasHighlights = !pageHighlights.empty();

  auto renderPage = [&]() {
    if (hasHighlights) {
      page->renderWithHighlights(renderer, fontId, orientedMarginLeft, orientedMarginTop, pageHighlights);
    } else {
      page->render(renderer, fontId, orientedMarginLeft, orientedMarginTop);
    }
  };

  renderPage();
  // Scan the status bar too: a CJK book/chapter title redirected to the SD
  // fallback font joins the page's single batch prewarm instead of triggering
  // its own SD pass after the scope ends.
  renderStatusBar();
  scope.endScanAndPrewarm();
  const auto tPrewarm = millis();

  const bool pageHasImages = page->hasImages();
  const bool pageHasImagesNeedingDecode = pageHasImages && page->hasImagesNeedingDecode();
  const bool manualRefreshPending = forcedRefreshPending;
  forcedRefreshPending = false;
  const bool fastOnly = fastRefreshOnce && !manualRefreshPending;
  fastRefreshOnce = false;
  const bool cleanImageBasePending = manualRefreshPending || (!fastOnly && pagesUntilFullRefresh <= 1);
  const bool needsTextGrayscale = SETTINGS.textAntiAliasing;
  const bool needsAnyGrayscale = needsTextGrayscale || pageHasImages;
  const bool tiledGrayscale = needsAnyGrayscale && renderer.supportsStripGrayscale();
  const bool overlapRefresh = tiledGrayscale && renderer.supportsAsyncRefresh() && !pageHasImages;
  auto renderGrayscalePass = [&]() {
    if (needsTextGrayscale) {
      renderPage();
    } else {
      page->renderImages(renderer, fontId, orientedMarginLeft, orientedMarginTop);
    }
  };

  if (pageHasImagesNeedingDecode) {
    page->renderWithImagePlaceholders(renderer, fontId, orientedMarginLeft, orientedMarginTop);
    renderStatusBar();
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    renderer.clearScreen();
  }

  renderPage();
  renderStatusBar();
  const auto tBwRender = millis();

  if (pageHasImages) {
    // Image pages use one base refresh before the grayscale pass. FAST leaves
    // the panel receptive to the gray waveform; pending cleanup still honors
    // the scheduled/manual HALF refresh.
    renderer.displayBuffer(cleanImageBasePending ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
    pagesUntilFullRefresh = 1;
  } else {
    if (fastOnly) {
      // Back from the dictionary: plain fast refresh, the half-refresh schedule is left untouched.
      if (overlapRefresh) {
        renderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
      } else {
        renderer.displayBuffer(HalDisplay::FAST_REFRESH);
      }
    } else {
      ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh, overlapRefresh);
    }
  }
  const auto tDisplay = millis();

  if (tiledGrayscale) {
    constexpr int STRIP_ROWS = 80;
    const int gh = renderer.getDisplayHeight();
    const int gwBytes = renderer.getDisplayWidthBytes();
    const size_t planeBytes = static_cast<size_t>(gwBytes) * gh;

    auto renderPlaneToBuffer = [&](const bool lsbPlane, uint8_t* buf) {
      renderer.setRenderMode(lsbPlane ? GfxRenderer::GRAYSCALE_LSB : GfxRenderer::GRAYSCALE_MSB);
      for (int y = 0; y < gh; y += STRIP_ROWS) {
        const int rows = (gh - y < STRIP_ROWS) ? (gh - y) : STRIP_ROWS;
        renderer.beginStripTarget(buf + static_cast<size_t>(y) * gwBytes, y, rows);
        renderer.clearScreen(0x00);
        renderGrayscalePass();
        renderer.endStripTarget();
      }
    };

    constexpr size_t PLANE_BUF_HEADROOM = 60000;
    constexpr size_t PLANE_BUF_MAX_ALLOC_RESERVE = 16 * 1024;
    const auto planeBufFits = [planeBytes] {
      return ESP.getFreeHeap() >= planeBytes + PLANE_BUF_HEADROOM &&
             ESP.getMaxAllocHeap() >= planeBytes + PLANE_BUF_MAX_ALLOC_RESERVE;
    };
    auto lsbPlaneBuf = (overlapRefresh && planeBufFits()) ? makeUniqueNoThrow<uint8_t[]>(planeBytes) : nullptr;
    auto msbPlaneBuf = (lsbPlaneBuf && planeBufFits()) ? makeUniqueNoThrow<uint8_t[]>(planeBytes) : nullptr;

    if (lsbPlaneBuf) {
      renderPlaneToBuffer(true, lsbPlaneBuf.get());
      if (msbPlaneBuf) renderPlaneToBuffer(false, msbPlaneBuf.get());
      const auto tGrayRender = millis();

      renderer.waitRefreshComplete();
      const auto tWait = millis();

      renderer.writeGrayscalePlaneStrip(true, lsbPlaneBuf.get(), 0, gh);
      if (msbPlaneBuf) {
        renderer.writeGrayscalePlaneStrip(false, msbPlaneBuf.get(), 0, gh);
      } else {
        renderPlaneToBuffer(false, lsbPlaneBuf.get());
        renderer.writeGrayscalePlaneStrip(false, lsbPlaneBuf.get(), 0, gh);
      }
      const auto tGrayWrite = millis();

      renderer.setRenderMode(GfxRenderer::BW);
      renderer.displayGrayBuffer();
      const auto tGrayDisplay = millis();

      renderer.cleanupGrayscaleWithFrameBuffer();
      const auto tEnd = millis();

      LOG_DBG("ERS",
              "Page render (tiled async): prewarm=%lums bw_render=%lums display=%lums gray_render=%lums "
              "wait=%lums gray_write=%lums gray_display=%lums cleanup=%lums total=%lums (planes buffered: %d)",
              tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, tGrayRender - tDisplay, tWait - tGrayRender,
              tGrayWrite - tWait, tGrayDisplay - tGrayWrite, tEnd - tGrayDisplay, tEnd - t0, msbPlaneBuf ? 2 : 1);
    } else {
      auto scratch = makeUniqueNoThrow<uint8_t[]>(static_cast<size_t>(gwBytes) * STRIP_ROWS);
      renderer.waitRefreshComplete();
      if (!scratch) {
        LOG_ERR("ERS", "OOM: grayscale strip scratch (%d bytes); skipping AA this page", gwBytes * STRIP_ROWS);
        if (overlapRefresh) {
          // The asynchronous B/W refresh does not rebuild the controller's
          // differential baseline. Re-sync it from the intact framebuffer.
          renderer.cleanupGrayscaleWithFrameBuffer();
        }
      } else {
        renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
        for (int y = 0; y < gh; y += STRIP_ROWS) {
          const int rows = (gh - y < STRIP_ROWS) ? (gh - y) : STRIP_ROWS;
          renderer.beginStripTarget(scratch.get(), y, rows);
          renderer.clearScreen(0x00);
          renderGrayscalePass();
          renderer.endStripTarget();
          renderer.writeGrayscalePlaneStrip(true, scratch.get(), y, rows);
        }
        const auto tGrayLsb = millis();

        renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
        for (int y = 0; y < gh; y += STRIP_ROWS) {
          const int rows = (gh - y < STRIP_ROWS) ? (gh - y) : STRIP_ROWS;
          renderer.beginStripTarget(scratch.get(), y, rows);
          renderer.clearScreen(0x00);
          renderGrayscalePass();
          renderer.endStripTarget();
          renderer.writeGrayscalePlaneStrip(false, scratch.get(), y, rows);
        }
        const auto tGrayMsb = millis();

        renderer.setRenderMode(GfxRenderer::BW);
        renderer.displayGrayBuffer();
        const auto tGrayDisplay = millis();

        renderer.cleanupGrayscaleWithFrameBuffer();
        const auto tCleanup = millis();

        const auto tEnd = millis();
        LOG_DBG("ERS",
                "Page render (tiled): prewarm=%lums bw_render=%lums display=%lums gray_lsb=%lums "
                "gray_msb=%lums gray_display=%lums cleanup=%lums total=%lums",
                tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, tGrayLsb - tDisplay, tGrayMsb - tGrayLsb,
                tGrayDisplay - tGrayMsb, tCleanup - tGrayDisplay, tEnd - t0);
      }
    }
  } else {
    if (needsAnyGrayscale) {
      if (!renderer.storeBwBuffer()) {
        LOG_ERR("ERS", "Failed to store BW buffer for grayscale render; skipping grayscale this page");
        return;
      }
      const auto tBwStore = millis();

      renderer.clearScreen(0x00);
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderGrayscalePass();
      renderer.copyGrayscaleLsbBuffers();
      const auto tGrayLsb = millis();

      renderer.clearScreen(0x00);
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderGrayscalePass();
      renderer.copyGrayscaleMsbBuffers();
      const auto tGrayMsb = millis();

      renderer.displayGrayBuffer();
      const auto tGrayDisplay = millis();
      renderer.setRenderMode(GfxRenderer::BW);
      renderer.restoreBwBuffer();
      const auto tBwRestore = millis();

      const auto tEnd = millis();
      LOG_DBG("ERS",
              "Page render: prewarm=%lums bw_render=%lums display=%lums bw_store=%lums "
              "gray_lsb=%lums gray_msb=%lums gray_display=%lums bw_restore=%lums total=%lums",
              tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, tBwStore - tDisplay, tGrayLsb - tBwStore,
              tGrayMsb - tGrayLsb, tGrayDisplay - tGrayMsb, tBwRestore - tGrayDisplay, tEnd - t0);
    } else {
      const auto tEnd = millis();
      LOG_DBG("ERS", "Page render: prewarm=%lums bw_render=%lums display=%lums total=%lums", tPrewarm - t0,
              tBwRender - tPrewarm, tDisplay - tBwRender, tEnd - t0);
    }
  }
}

void EpubReaderActivity::renderStatusBar() const {
  const int currentPage = section ? section->currentPage + 1 : 1;
  const float pageCount = section ? section->estimatedTotalPages() : 1;
  const float sectionChapterProg = (pageCount > 0) ? (static_cast<float>(currentPage) / pageCount) : 0;
  const float bookProgress = epub ? (epub->calculateProgress(currentSpineIndex, sectionChapterProg) * 100) : 0;

  std::string title;
  int textYOffset = 0;
  const auto sb = SETTINGS.statusBarSpec();

  if (sb.titleMode == CrossPointSettings::STATUS_BAR_TITLE::CHAPTER_TITLE) {
    title = tr(STR_UNNAMED);
    if (epub) {
      const int tocIndex = epub->getTocIndexForSpineIndex(currentSpineIndex);
      if (tocIndex != -1) {
        const auto tocItem = epub->getTocItem(tocIndex);
        title = tocItem.title;
      }
    }
  } else if (sb.titleMode == CrossPointSettings::STATUS_BAR_TITLE::BOOK_TITLE) {
    title = epub ? epub->getTitle() : "";
  }

  // Several chapters can share one file: show the pages of the current chapter, not of the whole file.
  // Cache the TOC anchors and their resolved page positions for this Section. renderStatusBar() runs
  // more than once during some page renders, so repeating the TOC scan and findAnchor() calls here
  // needlessly adds work to every page turn.
  int shownPage = currentPage;
  float shownCount = pageCount;
  if (section && epub) {
    if (chapterProgressCacheGeneration != sectionGeneration || chapterProgressCacheSpineIndex != currentSpineIndex) {
      chapterProgressAnchors.clear();
      for (int i = 0; i < epub->getTocItemsCount(); i++) {
        const auto entry = epub->getTocItem(i);
        if (entry.spineIndex == currentSpineIndex && !entry.anchor.empty()) {
          chapterProgressAnchors.push_back({entry.title, entry.anchor, std::nullopt});
        }
      }
      chapterProgressCacheGeneration = sectionGeneration;
      chapterProgressCacheSpineIndex = currentSpineIndex;
      chapterProgressCacheResolved = false;
    }

    // A background section build can reveal anchors that were not available on an earlier page.
    // Resolve them while building, then keep the completed positions for all subsequent page turns.
    const bool sectionBuilding = section->isBuilding();
    if (!chapterProgressCacheResolved || sectionBuilding) {
      for (auto& entry : chapterProgressAnchors) {
        entry.page = section->findAnchor(entry.anchor);
      }
      chapterProgressCacheResolved = !sectionBuilding && !section->isPartial();
    }

    int chapterStart = -1;
    float chapterEnd = pageCount;
    int unresolvedChapters = 0;  // chapters further on that are not laid out yet
    std::string chapterTitleInFile;
    for (const auto& entry : chapterProgressAnchors) {
      if (!entry.page) {
        unresolvedChapters++;
        continue;
      }
      if (*entry.page <= section->currentPage && *entry.page >= chapterStart) {
        chapterStart = *entry.page;
        chapterTitleInFile = entry.title;
      } else if (*entry.page > section->currentPage && static_cast<float>(*entry.page) < chapterEnd) {
        chapterEnd = static_cast<float>(*entry.page);
      }
    }
    if (chapterProgressAnchors.size() >= 2 && chapterStart >= 0) {
      shownPage = currentPage - chapterStart;
      if (chapterEnd >= pageCount && unresolvedChapters > 0) {
        // The next chapter is not laid out yet: share what is left of the file between the chapters ahead.
        chapterEnd = static_cast<float>(chapterStart) +
                     (pageCount - static_cast<float>(chapterStart)) / static_cast<float>(unresolvedChapters + 1);
      }
      shownCount = chapterEnd - static_cast<float>(chapterStart);
      if (sb.titleMode == CrossPointSettings::STATUS_BAR_TITLE::CHAPTER_TITLE) {
        title = chapterTitleInFile;
      }
    }
  }

  if (!automaticPageTurnActive) {
    GUI.drawStatusBar(renderer, bookProgress, shownPage, shownCount, title, 0, textYOffset, true, currentPageBookmarked,
                      section && (section->isBuilding() || section->isPartial()));
    return;
  }

  // Auto turn status bar:  "15 sec  [=====-----]  12/45"
  // The reading progress bar is always shown while auto turn runs, even with the status bar off.
  {
    constexpr int READING_PROGRESS_BAR_HEIGHT = 12;
    const size_t progress = static_cast<size_t>(bookProgress);
    renderer.fillRect(0, renderer.getScreenHeight() - READING_PROGRESS_BAR_HEIGHT,
                      renderer.getScreenWidth() * progress / 100, READING_PROGRESS_BAR_HEIGHT, true);
  }

  const int screenWidth = renderer.getScreenWidth();
  const int textY = renderer.getScreenHeight() - UITheme::getReservedStatusBarHeight() + 2;
  const int lineHeight = renderer.getLineHeight(SMALL_FONT_ID);

  // Seconds per page sits left of the bar (right aligned), the chapter page count right of it (left aligned),
  // each AUTO_TURN_TEXT_GAP away from the bar.
  constexpr int AUTO_TURN_TEXT_GAP = 10;
  constexpr int AUTO_TURN_EDGE_MARGIN = 5;
  const std::string secondsText = std::to_string(pageTurnDuration / 1000UL) + " sec";
  const bool pageCountEstimated = section && (section->isBuilding() || section->isPartial());
  const std::string pageText = std::to_string(shownPage) + "/" + std::to_string(static_cast<int>(shownCount));
  const int secondsWidth = renderer.getTextWidth(SMALL_FONT_ID, secondsText.c_str());
  // The usual ~ in front of the page count while the total is only an estimate.
  const int estimateWidth = pageCountEstimated ? renderer.getTextWidth(SMALL_FONT_ID, "~") + 2 : 0;
  const int pageWidth = estimateWidth + renderer.getTextWidth(SMALL_FONT_ID, pageText.c_str());

  // Bar: always 300px wide and centered, so the bar never changes its look.
  const int barWidth = 300;
  const int barHeight = UITheme::getInstance().getMetrics().progressBarHeight / 2;
  const int barX = (screenWidth - barWidth) / 2;
  const int barY = textY + (lineHeight - barHeight) / 2 - 1;

  renderer.drawText(SMALL_FONT_ID, std::max(barX - AUTO_TURN_TEXT_GAP - secondsWidth, AUTO_TURN_EDGE_MARGIN), textY,
                    secondsText.c_str());
  const int pageTextX = std::min(barX + barWidth + AUTO_TURN_TEXT_GAP, screenWidth - AUTO_TURN_EDGE_MARGIN - pageWidth);
  if (pageCountEstimated) {
    renderer.drawText(SMALL_FONT_ID, pageTextX, textY, "~");
  }
  renderer.drawText(SMALL_FONT_ID, pageTextX + estimateWidth, textY, pageText.c_str());

  // Dithered grey, no outline: a checkerboard of black and white pixels that fills from the left, in parts.
  const int partsFilled = std::min(static_cast<int>((millis() - lastPageTurnTime) / autoTurnPartMs), autoTurnParts);
  autoTurnDrawnParts = partsFilled;
  const int fillWidth = barWidth * partsFilled / autoTurnParts;
  for (int y = 0; y < barHeight; y++) {
    for (int x = (y & 1); x < fillWidth; x += 2) {
      renderer.drawPixel(barX + x, barY + y, true);
    }
  }
}

void EpubReaderActivity::navigateToHref(const std::string& hrefStr, const bool savePosition) {
  if (!epub) return;

  if (savePosition && section && footnoteDepth < MAX_FOOTNOTE_DEPTH) {
    savedPositions[footnoteDepth] = {currentSpineIndex, section->currentPage};
    footnoteDepth++;
    LOG_DBG("ERS", "Saved position [%d]: spine %d, page %d", footnoteDepth, currentSpineIndex, section->currentPage);
  }

  std::string anchor;
  const auto hashPos = hrefStr.find('#');
  if (hashPos != std::string::npos && hashPos + 1 < hrefStr.size()) {
    anchor = hrefStr.substr(hashPos + 1);
  }

  bool sameFile = !hrefStr.empty() && hrefStr[0] == '#';
  int targetSpineIndex = sameFile ? currentSpineIndex : epub->resolveHrefToSpineIndex(hrefStr);

  if (targetSpineIndex < 0) {
    LOG_DBG("ERS", "Could not resolve href: %s", hrefStr.c_str());
    if (savePosition && footnoteDepth > 0) footnoteDepth--;
    return;
  }

  {
    RenderLock lock;
    clearDeferredReposition();
    pendingAnchor = std::move(anchor);
    currentSpineIndex = targetSpineIndex;
    nextPageNumber = 0;
    section.reset();
  }
  requestUpdate();
  LOG_DBG("ERS", "Navigated to spine %d for href: %s", targetSpineIndex, hrefStr.c_str());
}

void EpubReaderActivity::restoreSavedPosition() {
  if (footnoteDepth <= 0) return;
  footnoteDepth--;
  const auto& pos = savedPositions[footnoteDepth];
  LOG_DBG("ERS", "Restoring position [%d]: spine %d, page %d", footnoteDepth, pos.spineIndex, pos.pageNumber);

  {
    RenderLock lock;
    clearDeferredReposition();
    currentSpineIndex = pos.spineIndex;
    nextPageNumber = pos.pageNumber;
    section.reset();
  }
  requestUpdate();
}

void EpubReaderActivity::loadCachedBookmarks() {
  cachedBookmarks.clear();
  if (cachedBookmarks.capacity() < initialBookmarkCacheCapacity) {
    cachedBookmarks.reserve(initialBookmarkCacheCapacity);
  }
  if (!epub) {
    currentPageBookmarked = false;
    return;
  }

  BookmarkFile::load(epub->getPath(), cachedBookmarks, cachedHighlights);
  updateBookmarkFlag();
}

void EpubReaderActivity::addBookmark() {
  if (!section || !epub) return;
  LOG_DBG("ERS", "Toggle bookmark at spine %d, page %d", currentSpineIndex, section ? section->currentPage : -1);
  int currentPage;
  int pageCount;
  {
    RenderLock lock;
    pageCount = section->estimatedTotalPages();
    currentPage = section->currentPage;
  }

  SavedProgressPosition progress = ProgressMapper::toSavedProgress(epub, getCurrentPosition());
  const ProgressRange pageRange = getPageProgressRange(epub, currentSpineIndex, currentPage, pageCount);

  const size_t bookmarkCountBeforeToggle = cachedBookmarks.size();
  cachedBookmarks.erase(std::remove_if(cachedBookmarks.begin(), cachedBookmarks.end(),
                                       [&](const BookmarkEntry& b) {
                                         return bookmarkMatchesProgress(b, currentSpineIndex, currentPage, pageCount,
                                                                        pageRange);
                                       }),
                        cachedBookmarks.end());
  if (cachedBookmarks.size() != bookmarkCountBeforeToggle) {
    currentPageBookmarked = false;
  } else {
    std::string pageText;
    if (currentPage >= 0 && currentPage < pageCount) {
      pageText = section->getTextFromSectionFile();
    }
    BookmarkEntry entry;
    entry.percentage = progress.percentage;
    entry.xpath = progress.xpath;
    entry.summary = BookmarkUtil::sanitizeBookmarkSummary(pageText);
    entry.computedSpineIndex = currentSpineIndex;
    entry.computedChapterPageCount = pageCount;
    entry.computedChapterProgress = currentPage;
    const std::optional<uint32_t> offset =
        currentPageVisibleOffset.has_value() ? currentPageVisibleOffset
        : (currentPage >= 0 && currentPage < section->pageCount)
            ? section->getVisibleTextOffsetForPage(static_cast<uint16_t>(currentPage))
            : std::nullopt;
    if (offset.has_value()) {
      entry.visibleTextOffset = *offset;
      entry.hasVisibleTextOffset = true;
    }
    cachedBookmarks.insert(cachedBookmarks.begin(), entry);
    currentPageBookmarked = true;
  }

  if (!BookmarkFile::save(epub->getPath(), cachedBookmarks, cachedHighlights)) {
    LOG_ERR("ERS", "Failed to save bookmarks");
  }
  requestUpdate();
}

void EpubReaderActivity::updateBookmarkFlag() {
  if (!section || !epub || cachedBookmarks.empty()) {
    currentPageBookmarked = false;
    return;
  }
  const int pageCount = section->estimatedTotalPages();
  const ProgressRange pageRange = getPageProgressRange(epub, currentSpineIndex, section->currentPage, pageCount);
  currentPageBookmarked = std::any_of(cachedBookmarks.begin(), cachedBookmarks.end(), [&](const BookmarkEntry& b) {
    return bookmarkMatchesProgress(b, currentSpineIndex, section->currentPage, pageCount, pageRange);
  });
}

ScreenshotInfo EpubReaderActivity::getScreenshotInfo() const {
  ScreenshotInfo info;
  info.readerType = ScreenshotInfo::ReaderType::Epub;
  if (epub) {
    snprintf(info.title, sizeof(info.title), "%s", epub->getTitle().c_str());
    info.spineIndex = currentSpineIndex;
  }
  if (section) {
    info.currentPage = section->currentPage + 1;
    info.totalPages = section->estimatedTotalPages();
    if (epub && epub->getBookSize() > 0 && info.totalPages > 0) {
      const float chapterProgress = static_cast<float>(section->currentPage) / static_cast<float>(info.totalPages);
      int pct = static_cast<int>(epub->calculateProgress(currentSpineIndex, chapterProgress) * 100.0f + 0.5f);
      if (pct < 0) pct = 0;
      if (pct > 100) pct = 100;
      info.progressPercent = pct;
    }
  }
  return info;
}

CrossPointPosition EpubReaderActivity::getCurrentPosition() const {
  const int currentPage = section ? section->currentPage : nextPageNumber;
  const int totalPages = section ? section->estimatedTotalPages() : cachedChapterTotalPageCount;
  std::optional<uint16_t> paragraphIndex;
  if (section && currentPage >= 0 && currentPage < section->pageCount) {
    const uint16_t paragraphPage =
        currentPage > 0 ? static_cast<uint16_t>(currentPage - 1) : static_cast<uint16_t>(currentPage);
    if (const auto pIdx = section->getParagraphIndexForPage(paragraphPage)) {
      paragraphIndex = *pIdx;
    }
  }

  CrossPointPosition localPos = {currentSpineIndex, currentPage, totalPages};
  if (section && currentPage >= 0 && currentPage < section->pageCount) {
    if (const auto offset = section->getVisibleTextOffsetForPage(static_cast<uint16_t>(currentPage))) {
      localPos.visibleTextOffset = *offset;
      localPos.hasVisibleTextOffset = true;
    }
  }
  if (paragraphIndex.has_value()) {
    localPos.paragraphIndex = *paragraphIndex;
    localPos.hasParagraphIndex = true;
  }
  return localPos;
}
