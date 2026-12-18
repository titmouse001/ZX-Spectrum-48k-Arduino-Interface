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

uint32_t Menu::lastButtonPressTime = 0;
uint32_t Menu::lastButtonHoldTime = 0;
uint16_t Menu::buttonDelay = MAX_REPEAT_KEY_DELAY;
uint16_t Menu::currentFileIndex = 0;
uint16_t Menu::startFileIndex = 0;
bool     Menu::buttonHeld = false;

constexpr uint8_t MENU_TEXT_COLOUR = COL::BRIGHT_BLACK_WHITE;
constexpr uint8_t MENU_DIR_COLOUR = COL::BRIGHT_BLACK_CYAN;
static uint8_t rowBaseColourCache[SCREEN_TEXT_ROWS];  // Cache highlight bars
constexpr uint8_t HEADER_LABEL_SIZE = 5;   // "[..]" + NUL
static const char HEADER_LABELS[2][HEADER_LABEL_SIZE] PROGMEM = { "[..]", "[/]" };  // in flash

static inline uint8_t headerRows() {
  return FolderPath::depth() > 1 ? 2 : FolderPath::depth();  // amount
}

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
  Utils::clearScreen(MENU_TEXT_COLOUR);
  uint16_t totalFiles = scanFolder();

  // did the folder contents grow
  uint16_t virtualTotalFiles = totalFiles + headerRows();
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

      if (currentFileIndex < headers) {
        // Folder root/back navigation
        uint16_t exitedFolderIndex;
        if (currentFileIndex == 0) {  // "[..]"
          exitedFolderIndex = FolderPath::pop();      // up one level
        } else {                      // "[/]"
          exitedFolderIndex = FolderPath::indexAt(0); // get index to folder just left
          FolderPath::resetToRoot();                  // to root/top-level 
        }
        SdCardSupport::syncRootToDepth();                       // current folder becomes root                   
        totalFiles = scanFolder(false);                         // re-count
        currentFileIndex = exitedFolderIndex + headerRows();    // highlight the folder we just left
        startFileIndex = (currentFileIndex / SCREEN_TEXT_ROWS) * SCREEN_TEXT_ROWS; // skip over nav parts if needed
      } else {
        // Regular File or Folder selection
        const uint16_t selectedIndex = currentFileIndex - headers;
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
            totalFiles = scanFolder(true);  // new subfolder
          } else {
            file->close();
            Input::waitForRelease();
            continue;     // DO NOTHING! Max depth reached!
          }
        } else {
          return file;  // Selection confirmed. Handing execution off to game launcher.
        }
      }
      Input::waitForRelease();
      Utils::clearScreen(MENU_TEXT_COLOUR); 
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
        Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + (newRow << 5), 32, COL::CYAN_BLACK);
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

     uint16_t actualFilesToSkip=0;
    // Parent-directory rows "[..]" and "[/]" (first page only)
    const uint8_t headers = headerRows();
    if (startFileIndex == 0) {
        for (uint8_t i = 0; i < headers; ++i) {
            rowBaseColourCache[row] = COL::BRIGHT_BLACK_GREEN;
            memcpy_P(textBuffer, HEADER_LABELS[i], HEADER_LABEL_SIZE);
            Draw::textLine(textBuffer, workingArea, row);
            ++row;
        }
    } else {
      actualFilesToSkip = startFileIndex-headers;
    }
    
    FatFile& file = SdCardSupport::getFile();
    while (file.openNext(&root, O_RDONLY)) {
        if (!file.isHidden()) {
            if (actualFilesToSkip>0) {
              actualFilesToSkip--;
            } else if (row < SCREEN_TEXT_ROWS) {
                const bool isDirectory = file.isDir();
                const uint8_t colour = isDirectory ? MENU_DIR_COLOUR : MENU_TEXT_COLOUR;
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
        memset(&rowBaseColourCache[row], MENU_TEXT_COLOUR, remaining);
        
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
  uint16_t virtualTotalFiles = totalFiles + headerRows(); // Skip the [..] / [/] rows added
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
  Utils::clearScreen(MENU_TEXT_COLOUR);
  return scanFolder(true);
}

uint16_t Menu::scanFolder(bool reset) {
  if (reset) {
    currentFileIndex = 0;
    startFileIndex = 0;
  }
  uint16_t totalFiles;
  boolean clear=true;
  while ((totalFiles = SdCardSupport::countSnapshotFiles()) == 0) {
    if (SdCardSupport::isInserted()) {
      if (FolderPath::inSubFolder()) break;   // empty sub - show "[..]" to get out!
      if (clear) {
        Utils::clearScreen(MENU_TEXT_COLOUR);
        clear = false;
      }
      Draw::text_P(80, 90, F("NO FILES FOUND"));
      Utils::delay16(20);
    } else {
      Utils::waitForSDCard_Blocking();
    }
  }
  return totalFiles;
}

void Menu::drawHighlightBar() {
    uint16_t rowOffset = (currentFileIndex - startFileIndex) << 5; 
    Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + rowOffset, 32, COL::CYAN_BLACK);
};