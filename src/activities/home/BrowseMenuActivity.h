#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "SettingInfo.h"
#include "activities/UiListActivity.h"

// Menu opened from Solum/Quartum's "Browse" button. All settings entries live
// directly in this single Menu; Hidden Features is the final Controls entry.
class BrowseMenuActivity final : public UiListActivity {
 public:
  explicit BrowseMenuActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

 private:
  enum class Entry : uint8_t {
    Spacer,
    Library,
    RecentBooks,
    SdFirmwareUpdate,
    RemapFrontButtons,
    ReaderSideButtons,
    HiddenFeatures,
    HomeTheme,
    TimeToSleep,
    SleepScreen,
    RefreshFrequency,
    WifiNetworks,
    FileTransfer,
    ClearReadingCache,
  };

  struct VisibleRow {
    bool isSection = false;
    bool isStandalone = false;  // bold action row outside every section
    int section = 0;            // index into kSections (section rows and their entries)
    Entry entry = Entry::Spacer;
  };

  static constexpr int SECTION_COUNT = 4;
  static constexpr int MAX_ROWS = SECTION_COUNT + 14;

  std::vector<SettingInfo> allSettings_;
  std::vector<VisibleRow> visibleRows_;
  std::vector<std::string> rowValues_;
  std::vector<freeink::ui::ListItem> rowItems_;
  bool sectionExpanded_[SECTION_COUNT] = {false, false, false, false};

  void rebuildVisibleRows();
  void rebuildRowItems();
  const SettingInfo* settingFor(Entry entry) const;
  void cycleSetting(const SettingInfo& setting);
  void openSleepTimeoutPicker();

  bool drawButtonHintDivider() const override { return true; }
  void onEnter() override;
  int listCount() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  void navigateButtons() override;
  void jumpToAdjacentSection(int direction);
  const char* headerTitle() const override;
  void drawChrome() override;
};
