#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "SettingInfo.h"
#include "activities/UiListActivity.h"

// Menu opened from Solum/Quartum's "Browse" button. The root contains only
// Files & Settings and Hidden Features; Files & Settings opens the collapsible sections.
class BrowseMenuActivity final : public UiListActivity {
 public:
  explicit BrowseMenuActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

 private:
  enum class Entry : uint8_t {
    Spacer,
    Settings,
    HiddenFeatures,
    Library,
    SdFirmwareUpdate,
    RecentBooks,
    ReaderFont,
    RemapFrontButtons,
    ReaderSideButtons,
    TimeToSleep,
    SleepScreen,
    RefreshFrequency,
    WifiNetworks,
    FileTransfer,
    CalibreWireless,
  };

  struct VisibleRow {
    bool isSection = false;
    int section = 0;  // index into kSections (section rows and their entries)
    Entry entry = Entry::Spacer;
  };

  static constexpr int SECTION_COUNT = 5;
  static constexpr int MAX_ROWS = SECTION_COUNT + 12;

  std::vector<SettingInfo> allSettings_;
  std::vector<VisibleRow> visibleRows_;
  std::vector<std::string> rowValues_;
  std::vector<freeink::ui::ListItem> rowItems_;
  bool sectionExpanded_[SECTION_COUNT] = {false, false, false, false, false};
  bool mainMenuOpen_ = false;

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
  void onRowAction(const freeink::ui::ActionEvent& event) override;
  void onBackButton() override;
  void navigateButtons() override;
  void jumpToAdjacentSection(int direction);
  const char* headerTitle() const override;
  void drawChrome() override;
};
