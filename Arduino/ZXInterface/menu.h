#ifndef MENU_H
#define MENU_H

#include <stdint.h>
#include "Constants.h"
//#include "FontData.h"

class FatFile;

class Menu {
public:
  static FatFile* handleMenu();

  static uint16_t currentFileIndex;
private:
  enum class Action : uint8_t {
    None,
    ActivateSelection,
    MoveUp,
    MoveDown,
    RedrawList
  };

  static uint32_t lastButtonPressTime;
  static uint32_t lastButtonHoldTime;
  static uint16_t buttonDelay;
  static uint16_t startFileIndex;
  static bool buttonHeld;

  static void drawFileList(); //bool updateText);
  static uint16_t scanFolder(bool reset = false);
  static uint16_t rebuildFromRoot();
  static Action processInput(uint16_t totalFiles);
  static void drawHighlightBar();
  static void  goPage(bool forward, uint8_t row, uint16_t total);
  static void showConfigMenu();

  };

#endif