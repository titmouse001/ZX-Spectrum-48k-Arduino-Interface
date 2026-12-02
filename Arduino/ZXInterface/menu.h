#ifndef MENU_H
#define MENU_H

#include <stdint.h>
#include "Constants.h"
//#include "FontData.h"

class FatFile;

class Menu {
public:
enum Button_t {
    BUTTON_NONE,
    BUTTON_BACK,
    BUTTON_MENU,
    BUTTON_ADVANCE,
    BUTTON_PAGE_UP,
    BUTTON_PAGE_DOWN,
    BUTTON_PAGE_OTHER
  };
  enum MenuAction_t {
    ACTION_NONE,
    ACTION_SELECT_FILE,
    ACTION_MOVE_UP,
    ACTION_MOVE_DOWN,
    ACTION_REFRESH_LIST
  };

  static FatFile* handleMenu();
  static Button_t getButton();

  static inline void waitForRelease() { while (Menu::getButton() != Menu::BUTTON_NONE);  }
  static inline void waitForAnyKey() { waitForRelease(); while (Menu::getButton() == Menu::BUTTON_NONE);  }

  //static void resetToRoot();
  static bool inSubFolder;
  static uint16_t currentFileIndex;
private:
  static uint32_t lastButtonPressTime;
  static uint32_t lastButtonHoldTime;
  static uint16_t buttonDelay;
  //static uint16_t currentFileIndex;
  static uint16_t startFileIndex;
  static bool buttonHeld;

  static void drawFileList(); //bool updateText);

  static uint16_t scanFolder(bool reset = false);
  static MenuAction_t getMenuAction(uint16_t totalFiles);

  static void drawHighlightBar();
  static void  goPage(bool forward, uint8_t row, uint16_t total);
  //static void invalidateCache();

  };

#endif