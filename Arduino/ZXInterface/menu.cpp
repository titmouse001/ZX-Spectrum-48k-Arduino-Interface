#include "Menu.h"
#include "Input.h"
#include "Constants.h"
#include "Utils.h"
#include "SdCardSupport.h"
#include "FolderPath.h"
#include "BufferManager.h"
#include "draw.h"
#include "Z80Bus.h"
#include "PacketTypes.h"
#include "Settings.h"

uint32_t Menu::lastButtonPressTime = 0;
uint32_t Menu::lastButtonHoldTime = 0;
uint16_t Menu::buttonDelay = MAX_REPEAT_KEY_DELAY;
uint16_t Menu::currentFileIndex = 0;
uint16_t Menu::startFileIndex = 0;
bool     Menu::buttonHeld = false;

static inline uint8_t headerRows() {
  return FolderPath::depth() > 1 ? 2 : FolderPath::depth();  // amount
}

static inline uint8_t menuTextColour() { return Settings::menuTextColour(); }
static inline uint8_t menuDirColour() { return Settings::menuDirectoryColour(); }
static inline uint8_t menuHighlightColour() { return Settings::menuHighlightColour(); }
static inline uint8_t configRows() { return FolderPath::inSubFolder() ? 0 : 1; }
static inline uint8_t specialRows() { return headerRows() + configRows(); }

constexpr uint8_t CONFIG_LABEL_SIZE = 9;  // "[CONFIG]" + NUL
static const char CONFIG_LABEL[CONFIG_LABEL_SIZE] PROGMEM = "[CONFIG]";
static uint8_t rowBaseColourCache[SCREEN_TEXT_ROWS];  // Cache highlight bars
constexpr uint8_t HEADER_LABEL_SIZE = 5;   // "[..]" + NUL
static const char HEADER_LABELS[2][HEADER_LABEL_SIZE] PROGMEM = { "[..]", "[/]" };  // in flash

// Batch-send row attributes as runs of matching colours.
static void drawAttributeRuns() {
  uint16_t attrAddr = ZX_SCREEN_ATTR_ADDRESS_START;
  uint8_t runStart = 0;
  uint8_t runColour = rowBaseColourCache[0];
  for (uint8_t i = 1; i < SCREEN_TEXT_ROWS; ++i) {
    if (rowBaseColourCache[i] != runColour) {
      const uint16_t runLength = (uint16_t)(i - runStart) << 5;
      Z80Bus::sendFillCommand(attrAddr, runLength, runColour);
      attrAddr += runLength; // next starting fill address
      runStart = i;
      runColour = rowBaseColourCache[i];
    }
  }

  // Flush the final remaining run up to SCREEN_TEXT_ROWS
  const uint16_t finalRunLength = (uint16_t)(SCREEN_TEXT_ROWS - runStart) << 5;
  Z80Bus::sendFillCommand(attrAddr, finalRunLength, runColour);
}

FatFile* Menu::handleMenu() {
  SdCardSupport::syncRootToDepth();    // Re-synchronize the menu
  Utils::clearScreen(menuTextColour());
  uint16_t totalFiles = scanFolder();

  // did the folder contents grow
  uint16_t virtualTotalFiles = totalFiles + specialRows();
  if (virtualTotalFiles > 0 && currentFileIndex >= virtualTotalFiles) {
    currentFileIndex = virtualTotalFiles - 1;
    startFileIndex = (currentFileIndex / SCREEN_TEXT_ROWS) * SCREEN_TEXT_ROWS;
  }

  drawFileList(); 
  drawHighlightBar();

  while (true) {

#ifdef _DEBUG_POOL_SIZE_ENABLED_
    Draw::text(0, 0, "_______");
    Draw::text(0, 8, "_______");
    char _c[8];
    itoa(BufferManager::poolOffsetLastMax, _c, 10);
    Draw::text(0, 0, _c);
    itoa(BufferManager::poolOffset, _c, 10);
    Draw::text(0, 8, _c);
#endif

    uint16_t lastIndex = currentFileIndex;
    Action action = processInput(totalFiles);

    if (!SdCardSupport::isInserted()) {
      Utils::waitForSDCard_Blocking(true);
      totalFiles = rebuildFromRoot();          // new card: start again from the top-level folder
      action     = Action::RedrawList;
    }

    if (action == Action::ActivateSelection) {
      const uint8_t headers = headerRows();
      const uint8_t configOffset = configRows();

      if (configOffset && currentFileIndex == 0) {
        showConfigMenu();
        Input::waitForRelease();
        Utils::clearScreen(menuTextColour());
        drawFileList();
        drawHighlightBar();
        continue;
      }

      if (currentFileIndex < (uint16_t)(configOffset + headers)) {
        // Folder root/back navigation. CONFIG occupies virtual row zero at SD root.
        const uint8_t navIndex = currentFileIndex - configOffset;
        uint16_t exitedFolderIndex;
        if (navIndex == 0) {  // "[..]"
          exitedFolderIndex = FolderPath::pop();      // up one level
        } else {              // "[/]"
          exitedFolderIndex = FolderPath::indexAt(0); // get index to folder just left
          FolderPath::resetToRoot();                  // to root/top-level
        }
        SdCardSupport::syncRootToDepth();
        totalFiles = scanFolder(false);
        currentFileIndex = exitedFolderIndex + specialRows();
        startFileIndex = (currentFileIndex / SCREEN_TEXT_ROWS) * SCREEN_TEXT_ROWS;
      } else {
        // Regular File or Folder selection
        const uint16_t selectedIndex = currentFileIndex - configOffset - headers;
        FatFile* file = SdCardSupport::openFileByIndex(selectedIndex);
        if (file == nullptr) {
          totalFiles = rebuildFromRoot();  // Stale listing as card has changed!
          drawFileList();
          drawHighlightBar();
          Input::waitForRelease();
          continue;
        }
        if (file->isDir()) {
          // Check if we are allowed to go deeper
          if (FolderPath::canEnter()) {
            FolderPath::push(selectedIndex);
            SdCardSupport::syncRootToDepth();
            totalFiles = scanFolder(true);
          } else {
            file->close();
            Input::waitForRelease();
            continue;
          }
        } else {
          return file;
        }
      }
      Input::waitForRelease();
      Utils::clearScreen(menuTextColour());
      drawFileList();
      drawHighlightBar();
      continue;
    }

    if (action == Action::RedrawList) {
      drawFileList();
      drawHighlightBar();
    } else if (action == Action::MoveDown || action == Action::MoveUp) {
      // Selection moved within the current page. Do not rescan the SD card.
      const uint16_t oldRow = lastIndex - startFileIndex;
      const uint16_t newRow = currentFileIndex - startFileIndex;
      if (oldRow < SCREEN_TEXT_ROWS) {
        Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + (oldRow << 5), 32, rowBaseColourCache[oldRow]);
      }
      if (newRow < SCREEN_TEXT_ROWS) {
        Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + (newRow << 5), 32, menuHighlightColour());
      }
    }
    Utils::delay16(MAX_BUTTON_READ_MILLISECONDS);  // debounce keys!
  }
}

void Menu::drawFileList() {
    FatFile& root = SdCardSupport::getRoot();
    root.seekSet(0UL);

    uint8_t  row = 0;
    uint16_t mark = BufferManager::getMark();
    char* textBuffer = (char*)BufferManager::allocate(ZX_FILENAME_MAX_DISPLAY_LEN + 1);
    uint8_t *workingArea = BufferManager::allocate(4 + 224);      // Packet buffer (4-byte header + font payload)

    // Send packet header with data
    const uint16_t commandAddr = cmd_addr(CMD_Copy32x7WithFixedStride);
    workingArea[0] = (uint8_t)(commandAddr >> 8);
    workingArea[1] = (uint8_t)(commandAddr);

     uint16_t actualFilesToSkip = 0;
    // CONFIG is a virtual root-only row; folder navigation rows follow it.
    const uint8_t headers = headerRows();
    const uint8_t configOffset = configRows();
    if (startFileIndex == 0) {
        if (configOffset) {
            rowBaseColourCache[row] = menuDirColour();
            memcpy_P(textBuffer, CONFIG_LABEL, CONFIG_LABEL_SIZE);
            Draw::textLine(textBuffer, workingArea, row);
            ++row;
        }
        for (uint8_t i = 0; i < headers; ++i) {
            rowBaseColourCache[row] = menuDirColour();
            memcpy_P(textBuffer, HEADER_LABELS[i], HEADER_LABEL_SIZE);
            Draw::textLine(textBuffer, workingArea, row);
            ++row;
        }
    } else {
      actualFilesToSkip = startFileIndex - configOffset - headers;
    }
    
    FatFile& file = SdCardSupport::getFile();
    while (file.openNext(&root, O_RDONLY)) {
        if (!file.isHidden()) {
            if (actualFilesToSkip>0) {
              actualFilesToSkip--;
            } else if (row < SCREEN_TEXT_ROWS) {
                const bool isDirectory = file.isDir();
                const uint8_t colour = isDirectory ? menuDirColour() : menuTextColour();
                rowBaseColourCache[row] = colour;

                uint8_t len = file.getDisplayName7(textBuffer, ZX_FILENAME_MAX_DISPLAY_LEN + 1);
                if (isDirectory && len < ZX_FILENAME_MAX_DISPLAY_LEN) {
                    textBuffer[len++] = '/';
                    textBuffer[len] = '\0';
                }

                Draw::textLine(textBuffer, workingArea, row);
                ++row;
            }
        }
        file.close();
    }

    // Clear leftover rows
    if (row < SCREEN_TEXT_ROWS) {
        const uint8_t remaining = SCREEN_TEXT_ROWS - row;
        memset(&rowBaseColourCache[row], menuTextColour(), remaining);
        
        do {
            Draw::textLineAtRow(row, NULL);
        } while (++row < SCREEN_TEXT_ROWS);

        // need a fillwithStride
    }

    drawAttributeRuns();
    BufferManager::freeToMark(mark);
}

void Menu::goPage(bool forward, uint8_t row, uint16_t total) {
  if (total == 0) { startFileIndex = 0; currentFileIndex = 0; return; }
  //if (row >= SCREEN_TEXT_ROWS) row = SCREEN_TEXT_ROWS - 1;   // defensive
  const uint16_t lastPage = ((total - 1) / SCREEN_TEXT_ROWS) * SCREEN_TEXT_ROWS;

  if (forward) {
    startFileIndex = (startFileIndex < lastPage) ? startFileIndex + SCREEN_TEXT_ROWS : 0;
  } else {
    startFileIndex = (startFileIndex >= SCREEN_TEXT_ROWS) ? startFileIndex - SCREEN_TEXT_ROWS : lastPage;
  }
  currentFileIndex = startFileIndex + row;
  if (currentFileIndex >= total) currentFileIndex = total - 1;
}

Menu::Action Menu::processInput(uint16_t totalFiles) {
  uint16_t virtualTotalFiles = totalFiles + specialRows(); // Include virtual menu rows
  static Input::Command lastCommand = Input::Command::None;
  const Input::Command command = Input::read();

  if (command == Input::Command::None) {
    lastCommand = Input::Command::None;   // release -> next press of any key clicks again
    buttonHeld = false;
    buttonDelay = MAX_REPEAT_KEY_DELAY;
    return Action::None;
  }

  bool clicked = false;
  if (command != lastCommand) {
    Utils::playClick();
    clicked = true;
  }
  lastCommand = command;

  if (command == Input::Command::Confirm) { 
    return Action::ActivateSelection;
  }

  const uint32_t now  = millis();
  if (buttonHeld && (now  - lastButtonHoldTime >= buttonDelay)) {  // speed up key repeat 
    buttonDelay = (buttonDelay > MIN_REPEAT_KEY_DELAY) ? buttonDelay - ADJUST_REPEAT_KEY_DELAY : MIN_REPEAT_KEY_DELAY;
    lastButtonHoldTime = now ;
  }

  if (!buttonHeld || (now - lastButtonPressTime >= buttonDelay)) {   // not held or delay elapsed
    Action action = Action::None;
    if (command == Input::Command::Advance) {
       // Move down or wrap to next page
      if (currentFileIndex < startFileIndex + SCREEN_TEXT_ROWS - 1 && currentFileIndex < virtualTotalFiles - 1) {
        currentFileIndex++;
        action = Action::MoveDown;
      } else {
        goPage(true, 0, virtualTotalFiles);         // wrap to top of next page
        action = Action::RedrawList;
      }
    } else if (command == Input::Command::Back) {
      // Move up or wrap to previous page
      if (currentFileIndex > startFileIndex) { // still inside current page
        currentFileIndex--;
        action = Action::MoveUp;
      } else {
        if (startFileIndex >= SCREEN_TEXT_ROWS) {  // valid previous page
          startFileIndex -= SCREEN_TEXT_ROWS;
          currentFileIndex = startFileIndex + SCREEN_TEXT_ROWS - 1;
        } else {  // 1st page wraps to last page
          goPage(false, SCREEN_TEXT_ROWS - 1, virtualTotalFiles); // wrap to bottom of prev page
        }
        action = Action::RedrawList;
      }
    } else if (command == Input::Command::PageDown) {
      // Jump forward a full page (Key 'P')
      goPage(true,  currentFileIndex - startFileIndex, virtualTotalFiles); // row captured pre-call
      action = Action::RedrawList;
    } else if (command == Input::Command::PageUp) {
      // Jump back a full page (Key 'O')
      goPage(false, currentFileIndex - startFileIndex, virtualTotalFiles);
      action = Action::RedrawList;
    }

    if (action != Action::None) {
      if (!clicked) {
        Utils::playClick();
      }
      buttonHeld = true;
      lastButtonPressTime = now ;
      lastButtonHoldTime = now ;
      return action;
    }
  }
  return Action::None;
}
 
uint16_t Menu::rebuildFromRoot() {
  FolderPath::resetToRoot();
  buttonHeld  = false;
  buttonDelay = MAX_REPEAT_KEY_DELAY;
  SdCardSupport::syncRootToDepth();
  Utils::clearScreen(menuTextColour());
  return scanFolder(true);
}

uint16_t Menu::scanFolder(bool reset) {
  if (reset) {
    currentFileIndex = 0;
    startFileIndex = 0;
  }
  uint16_t totalFiles;
  while ((totalFiles = SdCardSupport::countSnapshotFiles()) == 0) {
    if (SdCardSupport::isInserted()) {
      break;   // An empty folder is still navigable; root also has its CONFIG row.
    }
    Utils::waitForSDCard_Blocking();
  }
  return totalFiles;
}


namespace {

constexpr uint8_t CONFIG_ITEM_COUNT = 7;
constexpr uint8_t CONFIG_ROW_Y = 40;
constexpr uint8_t CONTROL_ITEM_COUNT = 8;
constexpr uint8_t CONTROL_ROW_Y = 40;

void drawConfigValue(uint8_t item, const Settings::DeviceSettings& values, uint8_t y) {
  switch (item) {
    case 0:
      Draw::text_P(168, y, values.uiSounds ? F("ON") : F("OFF"));
      break;
    case 1:
      Draw::text_P(168, y, F("Edit"));
      break;
    case 2:
      switch (values.menuTheme) {
      //  case Settings::THEME_BLUE:    Draw::text_P(168, y, F("Blue")); break;
        case Settings::THEME_GRAY:     Draw::text_P(168, y, F("Gray")); break;
        case Settings::THEME_MAGENTA: Draw::text_P(168, y, F("Magenta")); break;
        case Settings::THEME_GREEN:   Draw::text_P(168, y, F("Green")); break;
        case Settings::THEME_CYAN:    Draw::text_P(168, y, F("Cyan")); break;
        case Settings::THEME_YELLOW:  Draw::text_P(168, y, F("Yellow")); break;
        case Settings::THEME_WHITE:   Draw::text_P(168, y, F("White")); break;
        case Settings::THEME_OCEAN:   Draw::text_P(168, y, F("Ocean")); break;
        case Settings::THEME_FOREST:  Draw::text_P(168, y, F("Forest")); break;
        case Settings::THEME_AMBER:   Draw::text_P(168, y, F("Amber")); break;
        case Settings::THEME_SUNSET:  Draw::text_P(168, y, F("Sunset")); break;
        case Settings::THEME_MONO:    Draw::text_P(168, y, F("Mono")); break;
        case Settings::THEME_INVERT:  Draw::text_P(168, y, F("Invert")); break;
        case Settings::THEME_CLASSIC:
        default:                      Draw::text_P(168, y, F("Classic")); break;
      }
      break;
    case 3:
      switch (values.slowMoDefault) {
        case 1: Draw::text_P(168, y, F("Low")); break;
        case 2: Draw::text_P(168, y, F("Medium")); break;
        case 3: Draw::text_P(168, y, F("High")); break;
        default: Draw::text_P(168, y, F("Off")); break;
      }
      break;
    case 4: Draw::text_P(32, y, F("Defaults")); break;
    case 5: Draw::text_P(32, y, F("Save")); break;
    case 6: Draw::text_P(32, y, F("Cancel")); break;
  }
}

void drawConfigMenu(uint8_t selected, const Settings::DeviceSettings& values) {
  Utils::clearScreen(Settings::menuTextColour());
  Draw::text_P(110, 16, F("CONFIG"));

  for (uint8_t item = 0; item < CONFIG_ITEM_COUNT; ++item) {
    const uint8_t y = CONFIG_ROW_Y + item * 16;
    if (item == selected) {
      Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + ((y >> 3) << 5),
                              32, Settings::menuHighlightColour());
    }
    switch (item) {
      case 0: Draw::text_P(32, y, F("Clicks")); break;
      case 1: Draw::text_P(32, y, F("Joystick")); break;
      case 2: Draw::text_P(32, y, F("Theme")); break;
      case 3: Draw::text_P(32, y, F("SlowMo")); break;
      default: break;
    }
    drawConfigValue(item, values, y);
  }

}

void changeConfigValue(uint8_t item, int8_t direction) {
  Settings::DeviceSettings values = Settings::get();
  switch (item) {
    case 0:
      values.uiSounds = !values.uiSounds;
      break;
    case 2:
      values.menuTheme = (uint8_t)((values.menuTheme + Settings::THEME_COUNT + direction) % Settings::THEME_COUNT);
      break;
    case 3:
      values.slowMoDefault = (uint8_t)((values.slowMoDefault + 4 + direction) % 4);
      break;
    default:
      break;
  }
  Settings::set(values);
}

void drawControlInputName(uint8_t input, uint8_t y) {
  switch (input) {
    case Settings::PHYSICAL_RIGHT: Draw::text_P(168, y, F("Right")); break;
    case Settings::PHYSICAL_LEFT:  Draw::text_P(168, y, F("Left")); break;
    case Settings::PHYSICAL_DOWN:  Draw::text_P(168, y, F("Down")); break;
    case Settings::PHYSICAL_UP:    Draw::text_P(168, y, F("Up")); break;
    case Settings::PHYSICAL_FIRE1: Draw::text_P(168, y, F("Fire1")); break;
    case Settings::PHYSICAL_FIRE2: Draw::text_P(168, y, F("Fire2")); break;
  }
}

void drawControlsMenu(uint8_t selected, uint8_t physicalInput) {
  Utils::clearScreen(Settings::menuTextColour());
  Draw::text_P(100, 16, F("MAPPING"));

  for (uint8_t item = 0; item < CONTROL_ITEM_COUNT; ++item) {
    const uint8_t y = CONTROL_ROW_Y + item * 16;
    if (item == selected) {
      Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + ((y >> 3) << 5),
                              32, Settings::menuHighlightColour());
    }

    if (item == 0) {
      Draw::text_P(32, y, F("Input"));
      drawControlInputName(physicalInput, y);
    } else if (item <= 6) {
      const uint8_t outputIndex = item - 1;
      switch (outputIndex) {
        case 0: Draw::text_P(32, y, F("Right")); break;
        case 1: Draw::text_P(32, y, F("Left")); break;
        case 2: Draw::text_P(32, y, F("Down")); break;
        case 3: Draw::text_P(32, y, F("Up")); break;
        case 4: Draw::text_P(32, y, F("Fire1")); break;
        case 5: Draw::text_P(32, y, F("Fire2")); break;
      }
      const uint8_t outputBit = (uint8_t)(1U << outputIndex);
      const bool enabled = (Settings::getJoystickMapping(physicalInput) & outputBit) != 0;
      Draw::text_P(184, y, enabled ? F("[X]") : F("[ ]"));
    } else {
      Draw::text_P(32, y, F("Back"));
    }
  }
}

void toggleControlOutput(uint8_t selected, uint8_t physicalInput) {
  if (selected < 1 || selected > 6) return;
  const uint8_t outputBit = (uint8_t)(1U << (selected - 1));
  const uint8_t currentMask = Settings::getJoystickMapping(physicalInput);
  Settings::setJoystickMapping(physicalInput, currentMask ^ outputBit);
}

void showControlsMenu() {
  uint8_t selected = 0;
  uint8_t physicalInput = Settings::PHYSICAL_FIRE2;
  Input::waitForRelease();
  drawControlsMenu(selected, physicalInput);

  Input::Command lastCommand = Input::Command::None;
  uint32_t lastActionTime = 0;

  while (true) {
    const Input::Command command = Input::read();
    if (command == Input::Command::None) {
      lastCommand = Input::Command::None;
    } else {
      const uint32_t now = millis();
      const bool changed = command != lastCommand;
      const bool repeat = command != Input::Command::Confirm &&
                          (uint32_t)(now - lastActionTime) >= 220;
      if (changed || repeat) {
        lastCommand = command;
        lastActionTime = now;
        Utils::playClick();

        if (command == Input::Command::Back) {
          selected = (selected == 0) ? CONTROL_ITEM_COUNT - 1 : selected - 1;
        } else if (command == Input::Command::Advance) {
          selected = (selected + 1) % CONTROL_ITEM_COUNT;
        } else if (command == Input::Command::PageUp ||
                   command == Input::Command::PageDown) {
          const int8_t direction = (command == Input::Command::PageUp) ? 1 : -1;
          if (selected == 0) {
            physicalInput = (uint8_t)((physicalInput +
                Settings::PHYSICAL_INPUT_COUNT + direction) % Settings::PHYSICAL_INPUT_COUNT);
          } else {
            toggleControlOutput(selected, physicalInput);
          }
        } else if (command == Input::Command::Confirm) {
          if (selected == 0) {
            physicalInput = (uint8_t)((physicalInput + 1) % Settings::PHYSICAL_INPUT_COUNT);
          } else if (selected == 7) {
            Input::waitForRelease();
            return;
          } else {
            toggleControlOutput(selected, physicalInput);
          }
        }
        drawControlsMenu(selected, physicalInput);
      }
    }
    Utils::delay16(20);
  }
}

}  // namespace

void Menu::showConfigMenu() {
  const Settings::DeviceSettings original = Settings::get();
  uint8_t selected = 0;
  Input::waitForRelease();
  drawConfigMenu(selected, Settings::get());

  Input::Command lastCommand = Input::Command::None;
  uint32_t lastActionTime = 0;

  while (true) {
    const Input::Command command = Input::read();
    if (command == Input::Command::None) {
      lastCommand = Input::Command::None;
    } else {
      const uint32_t now = millis();
      const bool changed = command != lastCommand;
      const bool repeat = command != Input::Command::Confirm &&
                          (uint32_t)(now - lastActionTime) >= 220;
      if (changed || repeat) {
        lastCommand = command;
        lastActionTime = now;
        Utils::playClick();

        if (command == Input::Command::Back) {
          selected = (selected == 0) ? CONFIG_ITEM_COUNT - 1 : selected - 1;
        } else if (command == Input::Command::Advance) {
          selected = (selected + 1) % CONFIG_ITEM_COUNT;
        } else if (command == Input::Command::PageUp ||
                   command == Input::Command::PageDown) {
          if (selected == 1) {
            showControlsMenu();
          } else {
            changeConfigValue(selected, command == Input::Command::PageUp ? 1 : -1);
          }
        } else if (command == Input::Command::Confirm && selected == 1) {
          showControlsMenu();
        } else if (command == Input::Command::Confirm && selected == 4) {
          Settings::resetDefaults();
          selected = 0;
        } else if (command == Input::Command::Confirm && selected == 5) {
          Settings::save();
          return;
        } else if (command == Input::Command::Confirm && selected == 6) {
          Settings::set(original);
          return;
        } else if (command == Input::Command::Confirm && selected < 4) {
          changeConfigValue(selected, 1);
        }
        drawConfigMenu(selected, Settings::get());
      }
    }
    Utils::delay16(20);
  }
}

void Menu::drawHighlightBar() {
    uint16_t rowOffset = (currentFileIndex - startFileIndex) << 5; 
    Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + rowOffset, 32, menuHighlightColour());
};