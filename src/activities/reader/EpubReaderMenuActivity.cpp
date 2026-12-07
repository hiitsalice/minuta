#include "EpubReaderMenuActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <cstring>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "ReaderUtils.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "util/DictionaryRegistry.h"

namespace fui = freeink::ui;

EpubReaderMenuActivity::EpubReaderMenuActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                               const std::string& title, const int currentPage, const int totalPages,
                                               const int bookProgressPercent, const uint8_t currentOrientation,
                                               const bool hasFootnotes, const bool hasBookmarks, bool* categoryExpanded,
                                               int* selectedRow)
    : UiListActivity("EpubReaderMenu", renderer, mappedInput),
      title(title),
      pendingOrientation(currentOrientation),
      currentPage(currentPage),
      totalPages(totalPages),
      bookProgressPercent(bookProgressPercent),
      categoryExpanded(categoryExpanded),
      selectedRow(selectedRow) {
  buildMenuItems(menuItems, hasFootnotes, hasBookmarks);
  rebuildVisibleRows();
  if (selectedRow && *selectedRow >= 0 && *selectedRow < static_cast<int>(visibleRows.size()))
    nav.selected = *selectedRow;
}

void EpubReaderMenuActivity::onEnter() {
  UiListActivity::onEnter();
  if (selectedRow && *selectedRow >= 0 && *selectedRow < static_cast<int>(visibleRows.size()))
    nav.selected = *selectedRow;
}

void EpubReaderMenuActivity::rebuildVisibleRows() {
  visibleRows.clear();

  constexpr size_t NAVIGATION_START = 0;
  constexpr size_t NAVIGATION_END = 4;
  constexpr size_t TOOLS_START = 4;
  constexpr size_t TOOLS_END = 11;
  constexpr size_t APPEARANCE_START = 11;
  constexpr size_t APPEARANCE_END = 14;

  const auto addCategory = [this](const Category category, const size_t start, const size_t end) {
    const size_t categoryIndex = static_cast<size_t>(category);
    visibleRows.push_back({true, category, 0});

    if (!categoryExpanded[categoryIndex]) return;

    for (size_t i = start; i < end; ++i) visibleRows.push_back({false, category, i});
  };

  addCategory(Category::NAVIGATION, NAVIGATION_START, NAVIGATION_END);
  addCategory(Category::TOOLS, TOOLS_START, TOOLS_END);
  addCategory(Category::APPEARANCE, APPEARANCE_START, APPEARANCE_END);

  buildMenuRowItems();
}

void EpubReaderMenuActivity::buildMenuRowItems() {
  for (size_t i = 0; i < MAX_MENU_ITEMS; ++i) menuRowItems[i] = {};

  static constexpr const char* CATEGORY_LABELS[] = {
      "Navigation",
      "Tools",
      "Appearance",
  };

  for (size_t i = 0; i < visibleRows.size() && i < MAX_MENU_ITEMS; ++i) {
    const auto& row = visibleRows[i];
    fui::ListItem item;

    if (row.isCategory) {
      const size_t categoryIndex = static_cast<size_t>(row.category);
      item.label = CATEGORY_LABELS[categoryIndex];
      item.bold = true;
      item.labelXOffset = 21;
      item.leadingTriangleIndicator = true;
      item.triangleDown = categoryExpanded[categoryIndex];
    } else {
      const auto action = menuItems[row.menuIndex].action;
      if (action == MenuAction::TOOL_SHORTCUT) {
        item.label = "Tool Shortcut";
      } else if (action == MenuAction::DICTIONARY) {
        item.label = "Dictionary";
      } else if (action == MenuAction::SELECT_DICTIONARY) {
        item.label = I18N.get(StrId::STR_DICTIONARY_SET);
      } else {
        item.label = I18N.get(menuItems[row.menuIndex].labelId);
      }
    }

    item.actionValue = static_cast<int16_t>(i);
    menuRowItems[i] = item;
  }
}

void EpubReaderMenuActivity::buildMenuItems(std::vector<MenuItem>& items, bool hasFootnotes, bool hasBookmarks) {
  items.clear();
  items.reserve(14);

  (void)hasFootnotes;  // Endnote List is always listed.
  (void)hasBookmarks;  // Highlight List is always listed.

  // Navigation
  items.push_back({MenuAction::SELECT_CHAPTER, StrId::STR_SELECT_CHAPTER});
  items.push_back({MenuAction::GO_TO_PERCENT, StrId::STR_GO_TO_PERCENT});
  items.push_back({MenuAction::FOOTNOTES, StrId::STR_FOOTNOTES});
  items.push_back({MenuAction::AUTO_PAGE_TURN, StrId::STR_AUTO_TURN_SEC_PER_PAGE});

  // Tools
  items.push_back({MenuAction::TOOL_SHORTCUT, StrId::STR_LOOKUP});
  items.push_back({MenuAction::DICTIONARY, StrId::STR_LOOKUP});
  items.push_back({MenuAction::SELECT_DICTIONARY, StrId::STR_DICTIONARY_SET});
  items.push_back({MenuAction::HIGHLIGHT, StrId::STR_HIGHLIGHT});
  items.push_back({MenuAction::HIGHLIGHT_MARKER, StrId::STR_HIGHLIGHT_MARKER});
  items.push_back({MenuAction::BOOKMARKS, StrId::STR_HIGHLIGHT_LIST});
  items.push_back({MenuAction::SCREENSHOT, StrId::STR_SCREENSHOT_BUTTON});

  // Appearance
  items.push_back({MenuAction::STATUS_BAR, StrId::STR_CUSTOMISE_STATUS_BAR});
  items.push_back({MenuAction::TEXT_SETTINGS, StrId::STR_TEXT_SETTINGS});
  items.push_back({MenuAction::ROTATE_SCREEN, StrId::STR_ORIENTATION});
}

void EpubReaderMenuActivity::closeCancelled() {
  if (selectedRow) *selectedRow = nav.selected;
  ActivityResult result;
  result.isCancelled = true;
  result.data = MenuResult{-1, pendingOrientation, selectedPageTurnOption};
  setResult(std::move(result));
  finish();
}

bool EpubReaderMenuActivity::handleHomeGesture() {
  closeCancelled();
  return true;
}

void EpubReaderMenuActivity::activateIndex(const int index) {
  if (index < 0 || index >= static_cast<int>(visibleRows.size())) return;

  // The activated row leaves this screen (popup or finish), or changes the
  // visible list. Clear any lingering tap flash before either case.
  app.clearTapFlash();
  nav.selected = index;

  const auto row = visibleRows[static_cast<size_t>(index)];

  if (row.isCategory) {
    const size_t categoryIndex = static_cast<size_t>(row.category);
    categoryExpanded[categoryIndex] = !categoryExpanded[categoryIndex];

    // The category itself remains selected after the visible-row list changes.
    // Rebuilding from the category index preserves that selection naturally.
    rebuildVisibleRows();
    nav.followOnBuild = true;
    requestUpdate();
    return;
  }

  const auto selectedAction = menuItems[row.menuIndex].action;

  if (selectedAction == MenuAction::TOOL_SHORTCUT) {
    const uint8_t current = SETTINGS.readerToolShortcut < CrossPointSettings::READER_TOOL_SHORTCUT_COUNT
                                ? SETTINGS.readerToolShortcut
                                : static_cast<uint8_t>(CrossPointSettings::READER_TOOL_DICTIONARY);
    SETTINGS.readerToolShortcut =
        static_cast<uint8_t>((current + 1) % CrossPointSettings::READER_TOOL_SHORTCUT_COUNT);
    SETTINGS.saveToFile();
    buildMenuRowItems();
    requestUpdate();
    return;
  }

  if (selectedAction == MenuAction::ROTATE_SCREEN) {
    pendingOrientation = (pendingOrientation + 1) % static_cast<int>(orientationLabels.size());
    // Keep the menu upright. The reader applies the pending orientation
    // after this menu closes.

    nav.followOnBuild = true;
    requestUpdate(true);
    return;
  }

  if (selectedAction == MenuAction::HIGHLIGHT_MARKER) {
    SETTINGS.highlightMarkerEnabled = SETTINGS.highlightMarkerEnabled ? 0 : 1;
    SETTINGS.saveToFile();
    requestUpdate();
    return;
  }

  if (selectedAction == MenuAction::AUTO_PAGE_TURN) {
    selectedPageTurnOption = (selectedPageTurnOption + 1) % static_cast<int>(pageTurnLabels.size());
    requestUpdate();
    return;
  }

  if (selectedAction == MenuAction::SELECT_DICTIONARY) {
    std::vector<DictionaryEntry> dictionaries;
    DictionaryRegistry::discover(dictionaries);

    // Cycle through None, then each installed dictionary.
    size_t currentIndex = 0;
    for (size_t i = 0; i < dictionaries.size(); ++i) {
      if (std::strncmp(dictionaries[i].name.c_str(), SETTINGS.dictionaryName, sizeof(SETTINGS.dictionaryName) - 1) ==
          0) {
        currentIndex = i + 1;
        break;
      }
    }

    const size_t nextIndex = (currentIndex + 1) % (dictionaries.size() + 1);
    if (nextIndex == 0) {
      SETTINGS.dictionaryName[0] = '\0';
    } else {
      std::strncpy(SETTINGS.dictionaryName, dictionaries[nextIndex - 1].name.c_str(),
                   sizeof(SETTINGS.dictionaryName) - 1);
      SETTINGS.dictionaryName[sizeof(SETTINGS.dictionaryName) - 1] = '\0';
    }

    SETTINGS.saveToFile();
    buildMenuRowItems();
    requestUpdate();
    return;
  }

  if (selectedRow) *selectedRow = nav.selected;
  setResult(MenuResult{static_cast<int>(selectedAction), pendingOrientation, selectedPageTurnOption});
  finish();
}

void EpubReaderMenuActivity::navigateButtons() {
  const int count = listCount();
  if (count <= 0) return;

  // Taps move one row, just like ordinary lists.
  buttonNavigator.onNextRelease(
      [this, count] { moveSelectionTo(ButtonNavigator::nextIndex(activeNav().selected, count)); });
  buttonNavigator.onPreviousRelease(
      [this, count] { moveSelectionTo(ButtonNavigator::previousIndex(activeNav().selected, count)); });

  // Holds jump between category headings, matching Settings navigation.
  buttonNavigator.onNextContinuous([this] { jumpToAdjacentCategory(1); });
  buttonNavigator.onPreviousContinuous([this] { jumpToAdjacentCategory(-1); });
}

void EpubReaderMenuActivity::jumpToAdjacentCategory(const int direction) {
  // Category headings are the top-level destinations for held-button navigation.
  std::vector<size_t> topLevelRows;
  for (size_t i = 0; i < visibleRows.size(); ++i) {
    if (visibleRows[i].isCategory) topLevelRows.push_back(i);
  }
  if (topLevelRows.empty()) return;

  const int selected = activeNav().selected;
  size_t position = 0;
  bool selectedIsTopLevel = false;

  if (selected < 0 || static_cast<size_t>(selected) >= visibleRows.size()) {
    position = direction > 0 ? 0 : topLevelRows.size() - 1;
  } else {
    const auto& selectedRow = visibleRows[static_cast<size_t>(selected)];
    for (size_t i = 0; i < topLevelRows.size(); ++i) {
      if (topLevelRows[i] == static_cast<size_t>(selected)) {
        position = i;
        selectedIsTopLevel = true;
        break;
      }
      if (visibleRows[topLevelRows[i]].isCategory &&
          visibleRows[topLevelRows[i]].category == selectedRow.category) {
        position = i;
      }
    }

    if (selectedIsTopLevel) {
      position = direction > 0 ? (position + 1) % topLevelRows.size()
                               : (position + topLevelRows.size() - 1) % topLevelRows.size();
    } else if (direction > 0) {
      position = (position + 1) % topLevelRows.size();
    }
    // Holding backwards from a child first returns to its own category.
  }

  moveSelectionTo(static_cast<int>(topLevelRows[position]));
}

bool EpubReaderMenuActivity::handleButtons() {
  if (mappedInput.wasLongPressed(MappedInputManager::Button::Back, 700)) {
    if (selectedRow) *selectedRow = nav.selected;
    setResult(MenuResult{static_cast<int>(MenuAction::DELETE_CACHE), pendingOrientation, selectedPageTurnOption});
    finish();
    return true;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    closeCancelled();
    return true;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    activateIndex(nav.selected);
    return true;
  }

  return false;
}

void EpubReaderMenuActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);

  // Shift the complete menu content upward without changing its height.
  screen.setContentMargin(fui::Insets{static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight + 7),
                                      static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
                                      static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)),
                                      static_cast<int16_t>(safe.x)});

  // Minuta reader menu rows use the same 10pt UI size as the outer menus.
  uiTarget.setFont(fui::GfxRendererTarget::FONT_SMALL, UI_10_FONT_ID);
  uiTarget.setFont(fui::GfxRendererTarget::FONT_BODY, UI_10_FONT_ID);
  refreshSharedUiThemeTokens(uiTarget);

  for (size_t i = 0; i < visibleRows.size() && i < MAX_MENU_ITEMS; ++i) {
    const auto& row = visibleRows[i];

    if (row.isCategory) {
      const size_t categoryIndex = static_cast<size_t>(row.category);
      menuRowItems[i].triangleIndicator = true;
      menuRowItems[i].triangleDown = categoryExpanded[categoryIndex];
      menuRowItems[i].value = nullptr;
      continue;
    }

    const auto action = menuItems[row.menuIndex].action;

    if (action == MenuAction::TOOL_SHORTCUT) {
      static constexpr const char* TOOL_SHORTCUT_LABELS[] = {"Dictionary", "Highlight", "Screenshot"};
      const uint8_t shortcut = SETTINGS.readerToolShortcut < 3 ? SETTINGS.readerToolShortcut : 0;
      menuRowItems[i].value = TOOL_SHORTCUT_LABELS[shortcut];
    } else if (action == MenuAction::HIGHLIGHT_MARKER) {
      menuRowItems[i].value = SETTINGS.highlightMarkerEnabled ? "On" : "Off";
    } else if (action == MenuAction::ROTATE_SCREEN) {
      menuRowItems[i].value = I18N.get(orientationLabels[pendingOrientation]);
    } else if (action == MenuAction::AUTO_PAGE_TURN) {
      menuRowItems[i].value = pageTurnLabels[selectedPageTurnOption];
    } else if (action == MenuAction::SELECT_DICTIONARY) {
      selectedDictionaryValue =
          SETTINGS.dictionaryName[0] != '\0' ? SETTINGS.dictionaryName : I18N.get(StrId::STR_NONE_OPT);
      menuRowItems[i].value = selectedDictionaryValue.c_str();
    } else {
      menuRowItems[i].value = nullptr;
    }
  }

  fui::ListProps props;
  props.items = menuRowItems;
  props.count = static_cast<uint16_t>(visibleRows.size());
  props.action = ACTION_ROW;
  props.rowHeight = static_cast<int16_t>(metrics.listRowHeight);
  props.rowGap = 0;
  props.valueInset = 3;
  props.labelXOffset = 0;
  props.labelText = screen.theme().smallText;
  props.labelText.maxLines = 2;
  props.labelText.lineGap = 6;
  syncListViewport(screen, props);
  screen.list(props);
}

void EpubReaderMenuActivity::drawChrome() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect screen = UITheme::getInstance().getScreenSafeArea(renderer, true, false);

  // Header via GUI.drawHeader (already FreeInkUI-themed) for the battery
  // indicator; the rest of the screen renders through the app.
  GUI.drawHeader(renderer, Rect{screen.x, screen.y + metrics.topPadding - 6, screen.width, metrics.headerHeight},
                 title.c_str(), nullptr, false, false);
}

void EpubReaderMenuActivity::render(RenderLock&&) {
  renderer.clearScreen();
  drawChrome();

  renderUi();

  // Wrapped labels can make the actual visible row count smaller than the
  // fixed-height estimate. ListNav may correct the viewport after layout;
  // rebuild so the displayed rows match the corrected selection/viewport.
  for (int pass = 0; activeNav().consumeRebuildNeeded() && pass < 8; ++pass) {
    renderer.clearScreen();
    drawChrome();
    renderUi();
  }

  drawFooter();
  renderer.displayBuffer();
}
