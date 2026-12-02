#include "IngamePauseMenu.h"

#include <Arduino.h>

#include "BufferManager.h"
#include "SdCardSupport.h"
#include "Z80Bus.h"
#include "draw.h"
#include "menu.h"
#include "pin.h"
#include "utils.h"
#include "z80bus.h"
#include "PacketTypes.h"


constexpr uint16_t PM_INITIAL_DELAY = 380;
constexpr uint16_t PM_REPEAT_RATE = 120;
constexpr uint8_t PAUSE_XPOS = 80;
constexpr uint8_t PAUSE_YPOS_START = 48;
constexpr uint8_t HIGHLIGHT_OFFSET = PAUSE_YPOS_START / 8; 

constexpr uint8_t getY(int8_t line) { 
    return PAUSE_YPOS_START + (line * 8); 
}

#ifndef FPSTR
#define FPSTR(pstr) (reinterpret_cast<const __FlashStringHelper *>(pstr))
#endif

static const char SAVED_MSG[] PROGMEM = "SAVED";
static const char SAVING_MSG[] PROGMEM = "SAVING";

static uint8_t slowMoLevel = 0;  // 0=Off, 1=Low , 2=Med , 3=High 

void InGamePauseMenu::InGameMenuLoop_Blocking(uint8_t borderColour) {

  constexpr uint8_t INPUT_UP_MASK = 0b00001000;
  Utils::readJoystick();  // flush junk (Z80 rd/wr port 0x1f shared)

  uint8_t frameCounter = 0; // Tracks frames for staggering
  while (true) {
    if (slowMoLevel > 0) {
      bool runFrame = true;
      switch (slowMoLevel) {
        case 1: runFrame = (frameCounter % 4 != 3); break; // Run 3 frames, Miss 1
        case 2: runFrame = (frameCounter % 2 == 0); break; // Run 1 frame, Miss 1
        case 3: runFrame = (frameCounter % 4 == 0); break; // Run 1 frame, Miss 3
      }

      if (runFrame) {
        digitalWriteFast(Pin::Z80_BUSREQ, HIGH);  // Resume Z80
        Utils::delay16(20);   
      } else {   // defer frame (20ms of frame time)
        for (uint8_t i = 0; i < 10; i++) {
          digitalWriteFast(Pin::Z80_BUSREQ, HIGH);
          delayMicroseconds(50);   //  pulse allow Z80 RAM refresh
          digitalWriteFast(Pin::Z80_BUSREQ, LOW);
          delayMicroseconds(1950); //  rest of the 2ms now pauses cpu
        }
      }
      frameCounter++;
    } else {   // Normal speed
      digitalWriteFast(Pin::Z80_BUSREQ, HIGH);
    }

    uint8_t buttonData = Utils::readJoystick();
    if (buttonData & INPUT_FIRE2) {
      buttonData |= INPUT_UP_MASK;  // up  (BITS: XsfFUDLR)
    }

    // Joystick support: 'PORTD' register is updated with direction data.
    // (PCB INFO: Kempston joystick outputs to the data bus only when IORQ,RD and A7 are all LOW)
    PORTD = buttonData & INPUT_MASK;
    
    if (buttonData & INPUT_SELECT) {
      digitalWriteFast(Pin::Z80_BUSREQ, HIGH); 
      if (process(borderColour)) {
        break;  // back to game loader menu
      }
    }
  }
}


uint8_t InGamePauseMenu::getSelectedMenuOption_Blocking(uint8_t& selectedIndex) {

  unsigned long lastActionTime = 0;
  bool isRepeating = false;
  Menu::Button_t lastButton = Menu::BUTTON_NONE;

  while (true) {
    Utils::show5VoltRailStatus();

    Menu::Button_t currentButton = Menu::getButton();
    if (currentButton == Menu::BUTTON_NONE) {
      lastButton = Menu::BUTTON_NONE;
      isRepeating = false;
    } else {
      const unsigned long now = millis();
      const uint16_t delayThreshold = isRepeating ? PM_REPEAT_RATE : PM_INITIAL_DELAY;

      if (currentButton != lastButton || (now - lastActionTime) >= delayThreshold) {
        isRepeating = (currentButton == lastButton); 
        lastActionTime = now;
        lastButton = currentButton;

        if (currentButton == Menu::BUTTON_ADVANCE && selectedIndex < EXIT) {
          Utils::playClick();
          Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + ((selectedIndex + HIGHLIGHT_OFFSET) * 32),
                                  32, COL::BRIGHT_BLACK_WHITE);
          selectedIndex++;
        } else if (currentButton == Menu::BUTTON_BACK && selectedIndex > RESUME) {
          Utils::playClick();
          Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + ((selectedIndex + HIGHLIGHT_OFFSET) * 32),
                                  32, COL::BRIGHT_BLACK_WHITE);
          selectedIndex--;
        } else if (currentButton == Menu::BUTTON_MENU) {
          Utils::playClick();
          return selectedIndex;
        }
      }
    }
    Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + ((selectedIndex + HIGHLIGHT_OFFSET) * 32), 32, COL::CYAN_BLACK);
    Utils::delay16(20);
  }
}

static const char slowMoText[] PROGMEM = "Off\0Low\0Med\0High";
static const uint8_t slowMoIdx[4] = {0, 4, 8, 12}; 

// ----------------------------------------------------------------------------------------------
// HARDWARE SYNC: WATCHES /IORQ FOR A SAFE MOMENT TO BREAK IN USING NMI
// ----------------------------------------------------------------------------------------------
// PCB UPDATE: Nano pin A2 does double duty alongside ShiftRegClockPin.
//   A2 monitors /IORQ through a 1k resistor. The Nano switches A2 to input to
//   read /IORQ, then switches it back to output to drive ShiftRegClockPin.
//
// This is the NMI entry point for breaking into a running game.
//
// WHY: The safety monitor looks for a safe place to fire the NMI. Once it sees
// /IORQ asserted, there is a good chance the CPU is at a safe point: most games
// poll input (IN) when the stack is stable. Firing the NMI then will probably
// not kill the running game.

bool InGamePauseMenu::process(uint8_t borderColour) {
  uint8_t selectedIndex = 0;

  // Double Duty : Temporary Grab 'ShiftRegClockPin' as INPUT to monitor Z80's combined /M1 AND /IORQ lines.
  // As when /M1 and /IORQ are low it's an interrupt acknowledge cycle.
  pinModeFast(Pin::ShiftRegClockPin, INPUT);  // A2

  // ASM equivalent:
  //   while (digitalRead(A2) == HIGH); // Wait for external signal on A2
  //   NMI_LOW(); NMI_HIGH();           // Pulse NMI on A0 immediately
  asm volatile(
      // Wait for IORQ + RD to go LOW
      "1: sbic %[pin],2   \n\t"  // Check A2 (PC2)
      "rjmp 1b            \n\t"  // Loop while A2 is HIGH

      // Wait for the IN instruction to finish.
      ".rept 14            \n\t" 
      "nop                \n\t"
      ".endr              \n\t"

      "cbi  %[port],0     \n\t"    //  Trigger NMI (Drive A0 / PC0 LOW)
      "nop                \n\t"
      "nop                \n\t"
      "sbi  %[port],0     \n\t"   // Release NMI (Drive A0 / PC0 HIGH)
      :
      : [pin] "I"(_SFR_IO_ADDR(PINC)), [port] "I"(_SFR_IO_ADDR(PORTC)));

  pinModeFast(Pin::ShiftRegClockPin, OUTPUT);  // back to normal clock use

  //------------------------------------------------------------------------
  // At this point we are running of the stock ROM
  // Allow NMI routine time to reach it's idle loop
  Utils::delay16(1); 
  //------------------------------------------------------------------------
  // Swap out to use SNA ROM, it takes over with NOPs
  Z80Bus::setSnaRom();
  //------------------------------------------------------------------------
  // Wait for Z80 to hit SNA ROM's '.IngameHook'
  Utils::delay16(1); 
  //------------------------------------------------------------------------

  // storeZ80States allocates memory, and restoreZ80States frees it.
  // If exiting without calling restoreZ80States, free structs marker manually.
  Z80Registers* z80Registers = Utils::storeZ80States();
   // borderColour: using original snapshot loaded value as we can't extract this at game time!
  z80Registers->header.borderCol = borderColour; 

  //  Get filename before we destroy the shared working FatFile
  static char cacheDirName[ZX_FILENAME_MAX_DISPLAY_LEN + 1] = {0};  // todo alloc!
  if (cacheDirName[0] == '\0') {
      SdCardSupport::getFile().getDisplayName7(cacheDirName, ZX_FILENAME_MAX_DISPLAY_LEN);
      char* ext = strrchr(cacheDirName, '.');
      if (ext != nullptr) {
          *ext = '\0';
      }
  }

   // Save screen to scratch file
  Utils::saveMemory(SCRATCH_FILE, ZX_SCREEN_ADDRESS_START, ZX_SCREEN_BITMAP_SIZE + ZX_SCREEN_ATTR_SIZE);
  Menu::waitForRelease();  // just incase button is still held after entering pause menu
  
  Z80Bus::SetBorderColour(0);

  uint8_t result;
  do {
    Utils::clearScreen(COL::BRIGHT_BLACK_WHITE);
    Draw::text_P(PAUSE_XPOS, getY(-2), F("PAUSE MENU"));
    Draw::text_P(PAUSE_XPOS, getY(RESUME), F("Resume"));
    Draw::text_P(PAUSE_XPOS, getY(SAVE_SNA), F("Save"));
    Draw::text_P(PAUSE_XPOS, getY(POKE), F("Poke"));
    Draw::text_P(PAUSE_XPOS, getY(SCREENSHOT), F("Screenshot"));
    Draw::text_P(PAUSE_XPOS, getY(MEM_VIEW), F("Mem View"));

    // Draw visually clean SlowMo words instead of numbers
    Draw::text_P(PAUSE_XPOS, getY(MEM_SLOWMO), F("SlowMo"));

    // Sketch uses 28560 bytes (92%) 
//    switch(slowMoLevel) {
//      case 1:  Draw::text_P(PAUSE_XPOS+52, getY(MEM_SLOWMO), F("Low")); break;
//      case 2:  Draw::text_P(PAUSE_XPOS+52, getY(MEM_SLOWMO), F("Med")); break;
//      case 3:  Draw::text_P(PAUSE_XPOS+52, getY(MEM_SLOWMO), F("High")); break;
//      default: Draw::text_P(PAUSE_XPOS+52, getY(MEM_SLOWMO), F("Off")); break;
//    }

   // Sketch uses 28500 bytes (92%) of program storage space. 
  //  const char* p = (const char*)pgm_read_ptr(&slowMoText[slowMoIdx[slowMoLevel]]);
    Draw::text_P(PAUSE_XPOS+52, getY(MEM_SLOWMO), FPSTR(&slowMoText[slowMoIdx[slowMoLevel]]) );
    Draw::text_P(PAUSE_XPOS, getY(EXIT), F("Exit"));

    result = getSelectedMenuOption_Blocking(selectedIndex);

    Utils::clearScreen(COL::BRIGHT_BLACK_WHITE);
    Menu::waitForRelease();
    switch (result) {
      case SAVE_SNA:
        handleSaveSnapshot(z80Registers, cacheDirName);
        break;
      case POKE:
        handlePokeMenu();
        //Utils::searchAndDisplayGraphics();
        break;
      case MEM_VIEW:
        Utils::viewSpeccyMemory();
        break;
      case SCREENSHOT:
        handleTakeScreenshot();
        break;
      case RESUME:
        Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START, ZX_SCREEN_ATTR_SIZE, COL::BLACK_BLACK);
        break;
      case MEM_SLOWMO:
        slowMoLevel++;
        if (slowMoLevel > 3) {
          slowMoLevel = 0;
        }
        break;
      case EXIT:
        //Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START, ZX_SCREEN_ATTR_SIZE, COL::BLACK_BLACK);
        Utils::clearScreen(COL::BLACK_BLACK);
        BufferManager::freeToMark(z80Registers->AllocMark);
        // reseting cache - to trigger new collection
        cacheDirName[0] = '\0'; 
        return true;  // Exit game back to launcher
    }
  } while ( result != RESUME && result != EXIT);

  Menu::waitForRelease();
  
  // restore pause menu screen
  while (!Utils::loadMemory(SCRATCH_FILE, ZX_SCREEN_ADDRESS_START, ZX_SCREEN_BITMAP_SIZE + ZX_SCREEN_ATTR_SIZE)) {
    Utils::waitForSDCard_Blocking(true); 
  }

  Utils::restoreZ80States(z80Registers);
  // Give Z80 time to reach the next idle loop so the stock ROM can take control.
  Utils::delay16(1);               
  // About to restore the stock ROM and continue game
  // We need to put something useful on the output pins for joystick port 0x1F.
  PORTD = Utils::readJoystick() & INPUT_MASK; 
  // Stock rom escapes the idle loop via its NOPs
  Z80Bus::setStockRom();  
  // let the stock rom catch up
  Utils::delay16(1);       
  Utils::readJoystick();  // flush junk

  return false;
}

void InGamePauseMenu::handlePokeMenu() {
  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + (32*(64/8)), 32*(64/8), COL::BLACK_WHITE);
  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + 0, 10, COL::BRIGHT_GREEN_BLACK );
  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + 10, 12, COL::BRIGHT_CYAN_BLACK);
  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START + 22, 10, COL::BRIGHT_YELLOW_BLACK);
  Draw::text_P(8,0 ,    F("Enter=APPLY"));
  Draw::text_P(11*8, 0, F("Sym Shft=DEL"));
  Draw::text_P(23*8, 0, F("Space=ABORT"));
  Draw::text_P(128 - ((21*6)/2), 40, F("Enter address & value"));
  Draw::text_P(0, 48, F("e.g. JetPac: Infinite Lives, Poke: 25014,0"));
  Draw::text_P(128, 192 / 2, F(","));
  Draw::text_P(128 + 8, 192 / 2, F("___"));
  int16_t addr = readNumericInput_Blocking(5, 64, 192 / 2, "Poke:", 0x4000, 0xffff);
  int16_t value = readNumericInput_Blocking(3, 128, 192 / 2, ",", 0, 255);
  if (addr != -1 && value != -1) {
    Poke_Packet pkt(addr, value);
    Z80Bus::sendBytes8(reinterpret_cast<uint8_t*>(&pkt), sizeof(Poke_Packet));
  }
}

// ! valid addr of 65535 as -1
int16_t InGamePauseMenu::readNumericInput_Blocking(uint8_t maxDigits, int xPos, int yPos, const char* name, uint16_t min, uint16_t max) {
  Draw::text(xPos, yPos, name);

  xPos += strlen(name) * (SmallFont::FNT_WIDTH + SmallFont::FNT_GAP);
  xPos = (xPos + 7) & ~7; // Size Optimization: Replaces ((xPos + 7) / 8) * 8

  uint16_t  mark = BufferManager::getMark();
  char* buf = (char*)BufferManager::allocate(maxDigits + 1);

  while (true) {
    memset(buf, '_', maxDigits);
    buf[maxDigits] = '\0';

    uint8_t len = 0;
    uint8_t flash = 0;
    uint8_t prevKey = 0;

    // Inner loop handles text entry
    while (true) {
      uint8_t key = Z80Bus::getKeyboard();
      if (key != prevKey) {
        prevKey = key;
        if (key != 0) {
          Utils::playClick();
          if (key == 0x20) { // CANCEL key (Space) - Exit immediately
            BufferManager::freeToMark(mark);
            return -1;
          }
          if (key == 0x0D && len > 0 && buf[0] != '_') { // ENTER key
            break; 
          }
          if (key == 0x02 && len > 0) { // DEL key
            buf[--len] = '_';
            flash = 0;
          } 
          else if (key >= '0' && key <= '9' && len < maxDigits) { // Digit entry
            buf[len++] = key;
            flash = 0;
          }
        }
      }

      uint8_t cursorIdx = (len >= maxDigits) ? (maxDigits - 1) : len;
      char origChar = buf[cursorIdx];
      if (flash < 10) {  
        buf[cursorIdx] = 127; // Blink pattern 
      }

      Draw::text(xPos, yPos, buf);
      buf[cursorIdx] = origChar; // Restore after draw
      
      if (++flash > 20) flash = 0;
      Utils::delay16(20);
    }
   
    Draw::text(xPos, yPos, buf); // Clear cursor

    // Convert text to value
    uint32_t value = 0;   
    for (uint8_t i = 0; i < len; i++) {
      value = (value * 10) + (buf[i] - '0');
    }
    
    while (Z80Bus::getKeyboard() != 0); 

    if (value >= min && value <= max) {
      BufferManager::freeToMark(mark);
      return value; // Success path: cleanup memory and exit function
    }

    uint16_t targetAddr = ZX_SCREEN_ATTR_ADDRESS_START + ((yPos & ~7) << 2) + (xPos >> 3);
    uint8_t widthCells = ((maxDigits * 6) + 7) >> 3;

    Z80Bus::sendFillCommand(targetAddr, widthCells, COL::FLASH_RED_WHITE);
    Utils::delay16(1100);
    Z80Bus::sendFillCommand(targetAddr, widthCells, COL::BRIGHT_BLACK_WHITE);
  }
}

void InGamePauseMenu::handleTakeScreenshot() {
  // Restore the Speccy's screen from the scratch file to show the user something is happening
//  if (!Utils::loadMemory(SCRATCH_FILE, ZX_SCREEN_ADDRESS_START, ZX_SCREEN_BITMAP_SIZE + ZX_SCREEN_ATTR_SIZE)) {
//    return;
//  }
  while (!Utils::loadMemory(SCRATCH_FILE, ZX_SCREEN_ADDRESS_START, ZX_SCREEN_BITMAP_SIZE + ZX_SCREEN_ATTR_SIZE)) {
    Utils::waitForSDCard_Blocking(true); 
  }

  // copyScratchTo() uses SdCardSupport's internal file (FatFile) so keep it available!
  FatFile dir;
  static char filename[] = "Shot0000.SCR";  // will be modified
  if ( SdCardSupport::openOrCreateDirectory(dir, SHOTS_FOLDER) &&  SdCardSupport::findFreeFilename(dir, filename)) {
    Utils::clearTopBar();
    Draw::text(0, 0, filename);
    if (SdCardSupport::copyScratchTo(dir, filename)) {
        Draw::text_P(256-32,0, FPSTR(SAVED_MSG));
        Utils::delay16(2200);
    }
  }
  dir.close();
}

//static constexpr uint16_t HEAD_ID = 0xC0DE;
struct __attribute__ ((packed))  GameMeta {
//  uint16_t  head_id;   
  uint8_t   version;  // future thing : not used yet
  char      gameName[ZX_FILENAME_MAX_DISPLAY_LEN+1];
};

// handleSaveSnapshot saves the running game state to an SNA file inside a
// per-game folder.
//  A GAMEINFO.DAT file in the save folder records the real game name. So saves
//  route back to the SD game instead of creating a generic SD\SnapNNNN file.
//  Basically, the .dat file points to the correct save folder at root level.
//
// Snapshot landing folder is not always derivable from the loaded filename:
//   - Loaded Jetpac.sna from root     -> dirName = "Jetpac"
//   - Loaded Jetpac/Snap0005.SNA      -> dirName = "Snap0005"   <- not a folder
//
// GAMEINFO.DAT (hidden) stores the mapping "save folder name"
// so a reloaded snapshot routes back to SD:/<game>/ instead of creating
// SD:/SnapNNNN/.
void InGamePauseMenu::handleSaveSnapshot(Z80Registers* z80Registers,
                                         const char* dirName) {
  while (!Utils::loadMemory(SCRATCH_FILE, ZX_SCREEN_ADDRESS_START,
                            ZX_SCREEN_BITMAP_SIZE + ZX_SCREEN_ATTR_SIZE)) {
    Utils::waitForSDCard_Blocking(true);
  }

  FatFile dir, metaFile;
  GameMeta meta;
  SdCardSupport::syncRootToDepth();  // root = current browser folder

  if (metaFile.open(&SdCardSupport::getRoot(), GAMEINFO_DAT, O_READ)) {
    // ---- STRICT MODE ------------------------------------------------------
    // The loaded file was a snapshot; its folder is already tagged. Use the
    // persisted gameName to resolve the real save folder at SD root.
    metaFile.read(&meta, sizeof(meta));
    metaFile.close();
    SdCardSupport::reopenRoot();  // was duplicated on CREATE path
    if (meta.version != 1 || !dir.open(&SdCardSupport::getRoot(), meta.gameName, O_READ)) {
      return;
    }
  } else {
    // ---- CREATE MODE ------------------------------------------------------
    // Original .sna was loaded from root; dirName is the real folder name.
    // Helper reopens root and is idempotent: re-opens if the folder exists,
    // creates it otherwise. So subsequent saves reuse the same folder.
    if (!SdCardSupport::openOrCreateDirectory(dir, dirName)) return;

    // Tag the folder on first save only (O_EXCL makes this a no-op if
    // GAMEINFO.DAT exists)
    if (metaFile.open(&dir, GAMEINFO_DAT, O_WRITE | O_CREAT | O_EXCL)) {
      meta.version = 1;
      strncpy(meta.gameName, dirName, sizeof(meta.gameName) - 1);
      meta.gameName[sizeof(meta.gameName) - 1] = '\0';
      metaFile.write(&meta, sizeof(meta));
      int attribs = metaFile.attrib();
      if (attribs != -1) metaFile.attrib(attribs | FS_ATTRIB_HIDDEN);
      metaFile.close();
    }
  }

  char saveName[13] = "Snap0000.SNA";
  if (SdCardSupport::findFreeFilename(dir, saveName)) {
    //    Utils::dumpMemoryAsSnapshot(z80Registers, saveName, dir);

    FatFile& file = SdCardSupport::closeFile();
    if (!file.open(&dir, saveName, O_WRONLY | O_CREAT | O_TRUNC)) {
      return;
    }
    // SNA header
    file.write(z80Registers, sizeof(SNAHeader));
    // 1st Screen third
    constexpr uint16_t SECTION_SIZE = (ZX_SCREEN_WIDTH_BYTES * 64);
    Utils::streamZ80ToFile(file, ZX_SCREEN_ADDRESS_START, SECTION_SIZE);

    // Top third of screen saved - safe to spoil for progress text
    Utils::clearTopBar();
    Draw::text(0, 0, saveName);
    Draw::text_P(256 - 40, 0, FPSTR(SAVING_MSG));

    Utils::streamZ80ToFile(file, ZX_SCREEN_ADDRESS_START + SECTION_SIZE, ZX_SPECTRUM_48K_TOTAL_MEMORY - SECTION_SIZE);

    // Utils::streamZ80ToFile(file, ZX_SCREEN_ADDRESS_START + SECTION_SIZE,
    //                         ZX_SCREEN_TOTAL_SIZE - SECTION_SIZE);

    // Utils::streamZ80ToFile(file, ZX_SCREEN_ADDRESS_START + ZX_SCREEN_TOTAL_SIZE,
    //                        ZX_SPECTRUM_48K_TOTAL_MEMORY - ZX_SCREEN_TOTAL_SIZE);

    file.close();
    // Utils::clearTopBar();
    // Draw::text(0, 0, saveName);
    // Draw::text_P(256 - 32, 0, FPSTR(SAVED_MSG));
    // Utils::delay16(2000);
  }
}

// void InGamePauseMenu::handleSaveSnapshot(Z80Registers* z80Registers, const char* dirName) {
 
//   while (!Utils::loadMemory(SCRATCH_FILE, ZX_SCREEN_ADDRESS_START, ZX_SCREEN_BITMAP_SIZE + ZX_SCREEN_ATTR_SIZE)) {
//     Utils::waitForSDCard_Blocking(true); 
//   }

//   FatFile dir, metaFile;
//   GameMeta meta;
//   bool hasMeta = false;

//   SdCardSupport::syncRootToDepth(); // move root to the current browser folder

//   // Look for and read GAMEINFO.DAT in the currently navigated folder
//   if (metaFile.open(&SdCardSupport::getRoot(), GAMEINFO_DAT, O_READ)) {
//     hasMeta = true; 
//     metaFile.read(&meta, sizeof(meta));
//     metaFile.close();
//   }

//   // All save folders get created at root level using the games name
//   SdCardSupport::reopenRoot();  // root = SD:/

//   // GAMEINFO.DAT is just a tiny binary blob saying where that game's snapshot belongs.
//   // e.g. SD:/<gamesName>/GAMEINFO.DAT
//   //      SD:/<gamesName>/snap0001.sna

//   if (hasMeta) {
//     // STRICT MODE: We have a known game's save folder location - attempt to open it
//     if (!dir.open(&SdCardSupport::getRoot(), meta.gameName, O_READ)) {
//       return;  // Abort
//     }
//   } else {
//     // CREATE MODE: No folder or .dat file exists yet - create folder
//     if (!SdCardSupport::openOrCreateDirectory(dir, dirName)) {
//       return;  // Abort
//     }

//     // Folder must exist now, tag it - Write metadata
//     if (metaFile.open(&dir, GAMEINFO_DAT, O_RDWR | O_CREAT)) {   // O_TRUNC
//       //     meta.head_id = HEAD_ID;
//       meta.version = 1;
//       strncpy(meta.gameName, dirName, sizeof(meta.gameName));
//       metaFile.write(&meta, sizeof(meta));

//       // hide dat file
//       int currentAttribs = metaFile.attrib();
//       if (currentAttribs != -1) {
//         metaFile.attrib(currentAttribs | FS_ATTRIB_HIDDEN);
//       }

//       metaFile.close();
//     }
//   }

//   // Find a free slot inside our opened directory and dump the snapshot
//   static char saveName[13] = "Snap0000.SNA";
//   if (SdCardSupport::findFreeFilename(dir, saveName)) {
//     Utils::dumpMemoryAsSnapshot(z80Registers, saveName, dir);
//     Utils::clearTopBar();
//     Draw::text(0, 0, saveName);
//     Draw::text_P(256-32, 0, FPSTR(SAVED_MSG));
//     Utils::delay16(2000);
//   }
  
//   dir.close();
// }
