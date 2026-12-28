#include "ReaderDisplayActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "ReaderFontSizes.h"
#include "SdCardFontSystem.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
// One name per row, in list order.
constexpr StrId ROW_NAME_IDS[] = {StrId::STR_SIZE,          StrId::STR_LINE_SPACING, StrId::STR_SCREEN_MARGIN,
                                  StrId::STR_FOCUS_READING, StrId::STR_HYPHENATION,  StrId::STR_CUSTOMISE_STATUS_BAR};

constexpr StrId LINE_SPACING_IDS[] = {StrId::STR_TIGHT, StrId::STR_NORMAL, StrId::STR_WIDE, StrId::STR_EXTRA_WIDE};

// Size names shown in the list; any other point size falls back to "N pt".
void sizeLabel(const uint8_t pt, char* out, const size_t len) {
  switch (pt) {
    case 12:
      snprintf(out, len, "Tiny");
      break;
    case 14:
      snprintf(out, len, "Small");
      break;
    case 16:
      snprintf(out, len, "Medium");
      break;
    case 18:
      snprintf(out, len, "Large");
      break;
    case 20:
      snprintf(out, len, "Magnuta");
      break;
    default:
      snprintf(out, len, "%u pt", pt);
      break;
  }
}
}  // namespace

ReaderDisplayActivity::ReaderDisplayActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("ReaderDisplay", renderer, mappedInput) {}

const char* ReaderDisplayActivity::headerTitle() const { return tr(STR_READER_DISPLAY); }

void ReaderDisplayActivity::onEnter() {
  UiListActivity::onEnter();

  for (int i = 0; i < ROW_COUNT; i++) {
    rowItems_[i].label = I18N.get(ROW_NAME_IDS[i]);
    rowItems_[i].actionValue = static_cast<int16_t>(i);
  }

  nav.selected = 0;
  nav.followOnBuild = true;
  requestUpdate();
}

int ReaderDisplayActivity::previewTopPx() const {
  const auto& m = UITheme::getInstance().getMetrics();
  const int listTop = m.topPadding + m.headerHeight - 3 + (m.verticalSpacing > 6 ? m.verticalSpacing - 6 : 0);
  return listTop + ROW_COUNT * m.listRowHeight + m.verticalSpacing;
}

// Where the text of a real page would end: screen margin above the status bar band, which here
// sits on top of the button hints.
int ReaderDisplayActivity::previewBottomPx() const {
  const auto& m = UITheme::getInstance().getMetrics();
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  return renderer.getScreenHeight() - m.buttonHintsHeight - bottom - UITheme::getReservedStatusBarHeight() + 1 -
         SETTINGS.screenMargin;
}

std::string ReaderDisplayActivity::rowValueText(const Row row) const {
  switch (row) {
    case Row::Size: {
      const auto points = readerFontPointSizes(nullptr, "");
      char label[12];
      sizeLabel(snapToNearestPointSize(points, SETTINGS.fontPointSize), label, sizeof(label));
      return label;
    }
    case Row::LineSpacing: {
      const uint8_t v = SETTINGS.lineSpacing;
      return v < std::size(LINE_SPACING_IDS) ? I18N.get(LINE_SPACING_IDS[v]) : I18N.get(StrId::STR_NORMAL);
    }
    case Row::ScreenMargin:
      return std::to_string(SETTINGS.screenMargin);
    case Row::FocusReading:
      return SETTINGS.focusReadingEnabled ? tr(STR_STATE_ON) : tr(STR_STATE_OFF);
    case Row::Hyphenation:
      return SETTINGS.hyphenationEnabled ? tr(STR_STATE_ON) : tr(STR_STATE_OFF);
    case Row::StatusBar:
      return SETTINGS.statusBarEnabled ? tr(STR_STATE_ON) : tr(STR_STATE_OFF);
    default:
      return "";
  }
}

void ReaderDisplayActivity::buildScreen(UiScreen& screen) {
  uiTarget.setFont(fui::GfxRendererTarget::FONT_SMALL, UI_10_FONT_ID);
  uiTarget.setFont(fui::GfxRendererTarget::FONT_BODY, UI_10_FONT_ID);
  refreshSharedUiThemeTokens(uiTarget);

  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMargin(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight - 3), 0,
                                      static_cast<int16_t>(renderer.getScreenHeight() - previewTopPx()), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing > 6 ? metrics.verticalSpacing - 6 : 0));

  for (int i = 0; i < ROW_COUNT; i++) {
    rowValues_[i] = rowValueText(static_cast<Row>(i));
    rowItems_[i].value = rowValues_[i].c_str();
  }

  fui::ListProps props;
  props.items = rowItems_;
  props.count = static_cast<uint16_t>(ROW_COUNT);
  props.action = ACTION_ROW;
  props.valueInset = 3;
  props.rowHeight = static_cast<int16_t>(metrics.listRowHeight);
  props.rowGap = 0;
  props.labelText = screen.theme().smallText;
  props.labelText.maxLines = 2;
  props.labelText.lineGap = 6;
  syncListViewport(screen, props);
  screen.list(props);
}

void ReaderDisplayActivity::drawChrome() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding - 6, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_READER_DISPLAY));

  textsettings::renderPreview(renderer, previewLayout_, previewTopPx() + 12, previewBottomPx());

  if (SETTINGS.statusBarEnabled) {
    GUI.drawStatusBar(renderer, 75, 8, 32, "", metrics.buttonHintsHeight, 0, false);
  }
}

void ReaderDisplayActivity::drawFooter() {
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void ReaderDisplayActivity::activateIndex(const int index) {
  app.clearTapFlash();
  switch (static_cast<Row>(index)) {
    case Row::Size:
      cycleSize();
      return;
    case Row::LineSpacing:
      SETTINGS.lineSpacing = (SETTINGS.lineSpacing + 1) % static_cast<uint8_t>(std::size(LINE_SPACING_IDS));
      break;
    case Row::ScreenMargin: {
      const int current = std::clamp<int>(SETTINGS.screenMargin, CrossPointSettings::SCREEN_MARGIN_MIN,
                                          CrossPointSettings::SCREEN_MARGIN_MAX);
      const int next = current + CrossPointSettings::SCREEN_MARGIN_STEP;
      SETTINGS.screenMargin =
          next > CrossPointSettings::SCREEN_MARGIN_MAX ? CrossPointSettings::SCREEN_MARGIN_MIN : next;
      break;
    }
    case Row::FocusReading:
      SETTINGS.focusReadingEnabled = !SETTINGS.focusReadingEnabled;
      break;
    case Row::Hyphenation:
      SETTINGS.hyphenationEnabled = !SETTINGS.hyphenationEnabled;
      break;
    case Row::StatusBar:
      SETTINGS.statusBarEnabled = !SETTINGS.statusBarEnabled;
      break;
    default:
      return;
  }
  SETTINGS.saveToFile();
  requestUpdate();
}

// A size change reloads the font, so it holds the RenderLock.
void ReaderDisplayActivity::cycleSize() {
  const auto points = readerFontPointSizes(nullptr, "");
  const uint8_t current = snapToNearestPointSize(points, SETTINGS.fontPointSize);
  const auto it = std::find(points.begin(), points.end(), current);
  const size_t index = it == points.end() ? 0 : static_cast<size_t>(it - points.begin());
  {
    RenderLock lock;
    SETTINGS.fontPointSize = points[(index + 1) % points.size()];
    sdFontSystem.ensureLoaded(renderer);
  }
  SETTINGS.saveToFile();
  requestUpdate();
}
