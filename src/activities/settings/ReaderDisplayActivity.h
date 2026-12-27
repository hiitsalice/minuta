#pragma once

#include <cstdint>
#include <string>

#include "TextSettingsPreview.h"
#include "activities/UiListActivity.h"
#include "components/themes/BaseTheme.h"

// Reader display settings: one flat list with the live preview filling the rest of the screen,
// laid out like the bottom of a reader page. Confirm cycles the focused row to its next value.
class ReaderDisplayActivity final : public UiListActivity {
 public:
  ReaderDisplayActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;

 private:
  enum class Row : uint8_t { Size, LineSpacing, ScreenMargin, FocusReading, Hyphenation, StatusBar, Count };
  static constexpr int ROW_COUNT = static_cast<int>(Row::Count);

  int listCount() const override { return ROW_COUNT; }
  const char* headerTitle() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void drawChrome() override;
  void drawFooter() override;

  void cycleSize();
  std::string rowValueText(Row row) const;
  int previewTopPx() const;
  int previewBottomPx() const;

  textsettings::PreviewLayout previewLayout_;  // cached preview layout; relaid only on setting/geometry change

  // Labels/actionValue are set once in onEnter(); values are refreshed in place every buildScreen().
  std::string rowValues_[ROW_COUNT];
  freeink::ui::ListItem rowItems_[ROW_COUNT]{};
};
