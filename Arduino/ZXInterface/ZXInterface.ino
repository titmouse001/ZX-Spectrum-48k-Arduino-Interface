// This is an Arduino-Based ZX Spectrum Game Loader (by Paul Overy)
//
// This software uses the Arduino's ATmega328P Nano (2K SRAM, 32K flash & 1K EEPROM)
// IMPORTANT: Do not modify PORTB directly without preserving the clock/crystal bits
//
// -------------------------------------------------------------------------------------

// -------------------------------------------------------------------------------------
// To upload via an external programmer (USBasp) instead of the onboard USB chip. 
// Useful if the USB/Serial chip fails, and saves flash memory (frees ~512B by removing bootloader).
// Quick start guide: https://www.youtube.com/watch?v=ToKerwRR-70
// Drivers (Windows): https://zadig.akeo.ie/ (Select USBasp device -> install 'WinUSB' driver)
//
// For clone boards with ATmega328PB (which fail under standard "Arduino AVR Boards" -> "Arduino Nano"):
// 1. Board Selection: Tools > Board > MiniCore -> ATmega328
// 2. MiniCore Options: 
//    - Variant: "328PB"
//    - Clock: "External 16MHz"
//    - BOD: "BOD 2.7V"
//    - EEPROM: "EEPROM retained"
//    - LTO: "Enabled"
// 3. Programmer: Tools > Programmer -> "USBasp"
// 4. Upload Code: Sketch > Upload Using Programmer (Do NOT use "Burn Bootloader" unless changing fuses)
// -------------------------------------------------------------------------------------

// -------------------------------------------------------------------------------------
// NOTE: USING CLONES OF CLONES (LGT8F328P LQFP32 MiniEVB)
// Issue with the  LGT8F328 + SdFat combination (others also seen this)
// The LGT's SPI hardware isn't a 100% register-compatible ATmega328P clone, and
// the standard SD.h works while SdFat fails on the exact same hardware.
// THIS CHANGE FIXED IT FOR ME:
//    #define SPI_DRIVER_SELECT 1
// This forces SdFat to use the standard Arduino SPI driver rather than its optimized native one.
// BUT HAD TO UPLOAD USING "Arduino IDE 2.3.10"  (VSC extension wth same config same build/upload but just failed to run!!!)
// FOR NOW AVOID USING PURPLE NANO LGT8F328 - looking like support on latest arduino nano setup is breaking something!!!
// -------------------------------------------------------------------------------------

// see README.MD for more info

// last mem use was :
//Sketch uses 28800 bytes (93%) of program storage space. Maximum is 30720 bytes.
//Global variables use 1436 bytes (70%) of dynamic memory, leaving 612 bytes for local variables. Maximum is 2048 bytes.

// -mcall-prologues

#include <Arduino.h>
//#include <stdlib.h>
//#include <avr/wdt.h>
//#include <EEPROM.h>

#include "Utils.h"
#include "Menu.h"
#include "InGamePauseMenu.h"
#include "Draw.h"
#include "SdCardSupport.h"
#include "BufferManager.h"
#include "Z80Bus.h"
#include "SnapZ80.h"
#include "PacketTypes.h"
#include "PsgPlayer.h"
#include "AySna.h"
#include "pin.h"

// AY tune prompt is shown after selecting a multi-song .AY file.
int16_t selectAyTune_Blocking(uint16_t songCount, uint16_t defaultSong);
void handleAyStream(FatFile* pFile, int16_t songNumber);

void setup() {
  // *************************************************************************************
  // NOTE: To free up a pin, I removed the Arduino line used to reset the Z80 (/RESET). 
  // Because of this, the Z80 and the Arduino can now go out of sync at start-up.
  // To get around this, the A3 (ROM Half) pin has now been tied to GND via a 10K pull-down resistor,
  // so at power-up it defaults to LOW (SNA-ROM).
  // *************************************************************************************

  Z80Bus::setupPins();  // include setting ROM half to SNA ROM
  Utils::setupJoystick();

  // ----------------------------------------------------------------------
  // Attempting to sync with the Speccy: the Spectrum side has an extra HALT at start-up.
  Z80Bus::waitHalt_syncWithZ80();
  // At this point, HALT has been spotted by the Arduino, and we know it's OK to carry on.
  // ----------------------------------------------------------------------
  //
  // WARNING: Arduino pins default to LOW on power-up. Changing the pin to OUTPUT
  // generates a falling edge that triggers the Z80's edge-sensitive /NMI.
  // We have to be careful to do it here after the waitHalt_syncWithZ80 above,
  // since we no longer have the option to just reset the Z80, as we needed to free up a pin.
  pinModeFast(Pin::Z80_NMI, OUTPUT);
  //
  // Now we can go LOW/HIGH in a controlled pulse at start-up.
  digitalWriteFast(Pin::Z80_NMI, LOW);
  __asm__ __volatile__("nop\n\t nop\n\t");
  digitalWriteFast(Pin::Z80_NMI, HIGH);
  // After the above NMI pulse, the Z80 is now released from HALT.
  // We have now completed the setup on all our Arduino pins and kept the Arduino in sync.
  // ----------------------------------------------------------------------------------------

  // Use stock ROM or 0x2000 activation when select button or fire held at power up
  if (Utils::readJoystick() & (INPUT_FIRE2 | INPUT_SELECT)) {
    uint32_t startTime = millis();
    bool testRam = false;
    while (Utils::readJoystick() & (INPUT_FIRE2 | INPUT_SELECT)) {
      if (millis() - startTime >= 4000) {
        testRam = true;
        break;
      }
    }

    if (testRam) {
      uint8_t ResetJmpAddr[2] = {0x20, 0x0};  
      Z80Bus::sendBytes8(ResetJmpAddr, sizeof(ResetJmpAddr));  
      delayMicroseconds(12);  // fudge wait this for now - give PC time to end up at 0x2000
      while (true) { }
    } else {
      // Stock ROM boot - under 4 seconds
      Utils::stockRomBoot_Blocking();  // user pressing select again will exit
    }
  }

  // Display the version (remove sd card to view version)
  Utils::clearScreen(COL::CYAN_BLACK);
  Draw::text_P(256 - 24, 192 - 8, F(VERSION));
  Utils::waitForSDCard_Blocking();  // When blocking shows - "INSERT SD CARD"
  debug();
}

void loop() {
  
  FatFile* pFile = Menu::handleMenu();
  char extension[4];
  uint8_t amount =pFile->getExtension(extension, sizeof(extension));
  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START, ZX_SCREEN_ATTR_SIZE, COL::BLACK_BLACK);
  if (amount == 2 && strcasecmp(extension, "ay") == 0) {
    const uint16_t songCount = AySna::peekSongCount(pFile);
    const uint16_t defaultSong = AySna::peekDefaultSong(pFile);
    int16_t songNumber = -1;
    if (songCount > 1) {
      songNumber = selectAyTune_Blocking(songCount, defaultSong);
    }
    handleAyStream(pFile, songNumber);
  } else
  if (amount==3) {  
    if (strcasecmp(extension, "scr") == 0) {
      handleScrFile(pFile);
      Menu::currentFileIndex++; 
    } else if (strcasecmp(extension, "sna") == 0) {
     handleSnaFile(pFile);
    } else if (strcasecmp(extension, "z80") == 0) {
      handleZ80File(pFile);
    } else if (strcasecmp(extension, "psg") == 0) {
      PsgPlayer::play(pFile);
    } else if (strcasecmp(extension, "bmp") == 0) {
      Utils::loadBmpToScreen(*pFile);
      Menu::waitForAnyKey();
      Menu::waitForRelease();
    }
    else { //} if (strcasecmp(extension, "txt") == 0) {
      handleTxtFile(pFile);
    }
  }
  pFile->close();
}

// ---------------------
// .SCR FILE 
// ---------------------
void handleScrFile(FatFile* pFile) {
//  Utils::clearScreen(0);
  if (pFile->fileSize() == ZX_SCREEN_TOTAL_SIZE) {
    Z80Bus::transferSnaData(pFile); 
    Menu::waitForAnyKey();
   // Utils::clearScreen(0);
  }
}

// -------------------------------------------------------------------------------------
// SHARED HELPER: Hijack the Z80 and restore the 3 bytes corrupted by the temporary stack
// 
// Note: We don't need the extra stage to monitor the Z80's combined /RD and /IORQ lines here 
// (see InGamePauseMenu::process), since the game has just been launched from executeSnapshot and 
// waits for the next VBL. We should be safe, hopefully still inside the 50Hz maskable interrupt routine, 
// as game code doesn't tend to abuse the stack there.
// -------------------------------------------------------------------------------------
constexpr uint8_t TEMP_STACK_SIZE = 3; 

// Used when a load aborts after setting SP=$4003 but before the game starts.
// At that point the usual post-launch ROM swap path is unnecessary: the launcher
// can simply copy the three saved bytes back into fixed bank 5.
void restoreTemporaryStackBytes(const uint8_t* damagedScreenBytes) {
  MemoryPacket patchPkt(CMD_Copy, ZX_SCREEN_ADDRESS_START, TEMP_STACK_SIZE);
  Z80Bus::sendBytes8((uint8_t*)&patchPkt, sizeof(patchPkt));
  Z80Bus::sendBytes8((uint8_t*)damagedScreenBytes, TEMP_STACK_SIZE);
}

void restoreCorruptedScreenBytes(const uint8_t* damagedScreenBytes) {
  constexpr uint8_t DELAY_US = 25;

  delayMicroseconds(DELAY_US);
  digitalWriteFast(Pin::Z80_NMI, LOW);      // NMI will loop spin for STOCK_ROM -> SNA_ROM swap
  digitalWriteFast(Pin::Z80_NMI, HIGH);
  delayMicroseconds(DELAY_US);                    // Allow NMI routine time to reach its idle loop
  //
  // >>>  At this point we are now running the stock ROM  <<<
  //
  Z80Bus::setSnaRom();    // sna rom takes over loop spin with NOPs
  delayMicroseconds(DELAY_US);    // Wait for Z80 to hit SNA ROM's '.IngameHook'
  Z80Registers* z80Registers = Utils::storeZ80States();

  // !!! Patch the 3-bytes of screen RAM we used used as working memory !!!
  MemoryPacket patchPkt(CMD_Copy, ZX_SCREEN_ADDRESS_START, TEMP_STACK_SIZE);
  Z80Bus::sendBytes8((uint8_t*)&patchPkt, sizeof(patchPkt));
  Z80Bus::sendBytes8((uint8_t*)damagedScreenBytes, TEMP_STACK_SIZE);

  Utils::restoreZ80States(z80Registers);
  delayMicroseconds(DELAY_US);      // next idle loop so the stock ROM can take control

  // About to restore the stock ROM and continue game
  // We need to put something useful on the output pins for joystick port 0x1F.
  PORTD = Utils::readJoystick() & INPUT_MASK; 
  
  Z80Bus::setStockRom();      // again... stock rom escapes the idle loop via its NOPs
  delayMicroseconds(DELAY_US);      // Let the stock rom catch up
}

void launchSnapshot(Z80Registers* regs, const uint8_t* damagedScreenBytes, uint8_t allocMark) {
  Menu::waitForRelease();
  
  uint8_t borderColour = regs->header.borderCol;
  Z80Bus::executeSnapshot(regs);
  restoreCorruptedScreenBytes(damagedScreenBytes);
  BufferManager::freeToMark(allocMark);

  InGamePauseMenu::InGameMenuLoop_Blocking(borderColour);
  Z80Bus::setSnaRom();
  // Return the launcher to its default bank after exiting a game. Keep paging
  // enabled so another 128K SNA can be loaded without a hardware reset.
  // If the snapshot set 7FFD bit 5, the Spectrum itself ignores this write.
  Z80Bus::pageRam7FFD(0x00);
}

// fudge here for now
int16_t selectAyTune_Blocking(uint16_t songCount, uint16_t defaultSong) {
  constexpr int TITLE_X = 80;
  constexpr int TITLE_Y = 48;
  constexpr int INFO_X = 88;
  constexpr int INFO_Y = 80;
  constexpr int EXIT_INFO_Y = 120;

  if (songCount < 2) return -1;
  if (defaultSong < 1 || defaultSong > songCount) defaultSong = 1;

  uint16_t selectedSong = defaultSong;
  char selectedText[3+1+1+1]; // (+1 skip char), (+1 '/'), (+1 null)
  char* countText = &selectedText[0];  // reused
  itoa((int)songCount, countText, 10);

  Menu::waitForRelease();
  while (Z80Bus::getKeyboard() != 0) {
    Utils::delay16(20);
  }

  Utils::clearScreen(COL::BLACK_WHITE);
  Draw::text_P(TITLE_X, TITLE_Y, F("SELECT TUNE:"));
  Draw::text(TITLE_X + (13*8), TITLE_Y, countText);
  Draw::text_P(INFO_X, INFO_Y, F("Q/A & ENTER=Play"));
  Draw::text_P(32, EXIT_INFO_Y, F("(NOTE:Interface button exits player)"));

  uint8_t previousKey = 0;
  while (true) {
    itoa((int)(selectedSong+1000), selectedText, 10);  // zero-pad hack (&selectedText[1] to use now)
    selectedText[4]='/';
    selectedText[5]='\0';
    Draw::text(TITLE_X+(10*8), TITLE_Y, selectedText+1); // +1 to skip +1000 hack
   // const uint8_t key = Z80Bus::getKeyboard();
    Menu::Button_t key = Menu::getButton();

    if (key == Menu::ACTION_NONE) {
      previousKey = 0;
    } else if (key != previousKey) {
      previousKey = key;
      if (key ==Menu::BUTTON_BACK || key ==Menu::BUTTON_PAGE_DOWN ) {  //Q
        if (selectedSong < songCount) ++selectedSong;
      } else if (key == Menu::BUTTON_ADVANCE  || key ==Menu::BUTTON_PAGE_UP   ) {  //A
        if (selectedSong > 1) --selectedSong;
      } else if (key ==  Menu::BUTTON_MENU) {  // ENTER: play the displayed tune
       // while (Z80Bus::getKeyboard() != 0) Utils::delay16(20);
        Menu::waitForRelease();
        return (int16_t)selectedSong;
      } else {
        Utils::delay16(20);
        continue;
      }
      Utils::playClick();
    }
    Utils::delay16(20);
  }
}


// AY is converted and then loaded into Speccy via existing .SNA routines
void handleAyStream(FatFile* pFile, int16_t songNumber) {
  Z80Bus::setStackCommand(ZX_SCREEN_ADDRESS_START + TEMP_STACK_SIZE);

  uint16_t mark = BufferManager::getMark();
  Z80Registers* regs = (Z80Registers*)BufferManager::allocate(sizeof(Z80Registers));
  uint8_t damagedScreenBytes[TEMP_STACK_SIZE];

  if (AySna::streamToSpectrum(pFile, regs, damagedScreenBytes, songNumber)) {
    launchSnapshot(regs, damagedScreenBytes, mark);
    AySna::stop();  // retained to clear the loader's active-song status
  } else {
    AySna::stop();
    BufferManager::freeToMark(mark);
    Z80Bus::setStackCommand(0xFFFF);
    Utils::clearScreen(COL::BLACK_WHITE);
    Draw::text_P(0, 0, F("AY load error"));
    Menu::waitForAnyKey();
  }
}

// showLoadError can be Used by both .sna and .z80 snapshot files (headerInfo will be null for .sna)
void showLoadError(FatFile* pFile, const SnapZ80::Z80HeaderInfo* headerInfo,
                   const __FlashStringHelper* reason = NULL) {
  Utils::clearScreen(COL::BLACK_WHITE);
  Utils::clearTopBar(COL::FLASH_RED_WHITE);
  Draw::text_P(0, 0, F("Load Error:"));

  uint16_t  mark = BufferManager::getMark();
  char* buf = (char*)BufferManager::allocate(ZX_FILENAME_MAX_DISPLAY_LEN + 1);
  pFile->getDisplayName7(buf, ZX_FILENAME_MAX_DISPLAY_LEN);
  Draw::text(12*6, 0, buf);
  BufferManager::freeToMark(mark);

  if (reason) {
    Draw::text_P(0, 20, reason);
  } else if (headerInfo && SnapZ80::getMachineDetails(headerInfo->version, headerInfo->hw_mode) == MACHINE_128K) {
    Draw::text_P(0, 20, F("128K not supported"));
  }
  Menu::waitForAnyKey();
}

// -----------------------------------------------------------------------------------------------
// NOTES: Exiting the menu and restoring the snapshot (.sna/.z80). Before doing this, we must relocate the 
// Speccys Z80 stack to a safe working area. The menu defaults to 0xFFFF, which is a bad idea while loading a game.
// We set a temporary stack in screen memory (0x4000). This is safe because:
// - 0x4000 contains the Z80 "jp <patched-start-addr>" bootstrap instruction.       (JP = [1] byte)
// - We reuse 0x4003 for temporary 1-deep push/pop (at 0x4001/02).                  (STACK = [2] bytes)
// This temporary SP is later set by the load process to the games correct stack.
//
// We can safely (99.999%) set the SP at screen location during loading and simply sacrifice/corrupt [2] + [1] bytes.
// -----------------------------------------------------------------------------------------------

// -----------------------------------------------------------------------------------------------
// .SNA FILE 
// -----------------------------------------------------------------------------------------------
void handleSnaFile(FatFile* pFile) {
  const uint32_t fileSize = pFile->fileSize();
  const bool is48K = fileSize == SNAPSHOT_FILE_SIZE_48K;
  const bool is128K = fileSize == SNAPSHOT_FILE_SIZE_128K ||
                      fileSize == SNAPSHOT_FILE_SIZE_128K_DUP;

  if (!is48K && !is128K) {
    showLoadError(pFile, NULL);
    return;
  }

  uint16_t mark = BufferManager::getMark();
  Z80Registers* regs = (Z80Registers*)BufferManager::allocate(sizeof(Z80Registers));
  if (!regs || !pFile->seekSet(0) ||
      pFile->read((void*)&regs->header, sizeof(SNAHeader)) != sizeof(SNAHeader)) {
    BufferManager::freeToMark(mark);
    showLoadError(pFile, NULL);
    return;
  }

  // These first three bytes are used as the launcher's temporary stack and
  // restored immediately after the game starts.
  uint8_t damagedScreenBytes[TEMP_STACK_SIZE];
  if (pFile->read(damagedScreenBytes, TEMP_STACK_SIZE) != TEMP_STACK_SIZE) {
    BufferManager::freeToMark(mark);
    showLoadError(pFile, NULL);
    return;
  }

  // Put the Z80 stack in fixed bank 5. Besides protecting the screen bytes,
  // this keeps the stack valid while the $C000 window is paged to other banks.
  Z80Bus::setStackCommand(ZX_SCREEN_ADDRESS_START + TEMP_STACK_SIZE);

  constexpr bool ENABLE_LOADING_EFFECTS = true;

  if (is48K) {
    // Use the standard 48K-compatible map (banks 5, 2 and 0), but do not set
    // 7FFD bit 5: the launcher must remain able to load another 128K SNA later.
    Z80Bus::pageRam7FFD(0x00);
    regs->Z80Snapshot = false; // 48K SNA stores PC on the stack

    // Header + first three bytes have already been consumed.
    if (!Z80Bus::transferSnaData(pFile, ZX_SCREEN_ADDRESS_START + TEMP_STACK_SIZE,
                                 ZX_SPECTRUM_48K_TOTAL_MEMORY - TEMP_STACK_SIZE,
                                 ENABLE_LOADING_EFFECTS)) {
      Z80Bus::setStackCommand(0xFFFF);
      restoreTemporaryStackBytes(damagedScreenBytes);
      BufferManager::freeToMark(mark);
      showLoadError(pFile, NULL);
      return;
    }
  } else {
    // The 128K format puts PC, the last $7FFD value and the TR-DOS flag after
    // the initial 48K image. Read/validate this trailer before modifying RAM.
    uint8_t trailer[4];
    if (!pFile->seekSet(SNA_128K_RAM_OFFSET) ||
        pFile->read(trailer, sizeof(trailer)) != sizeof(trailer)) {
      Z80Bus::setStackCommand(0xFFFF);
      restoreTemporaryStackBytes(damagedScreenBytes);
      BufferManager::freeToMark(mark);
      showLoadError(pFile, NULL);
      return;
    }

    const uint16_t pc = (uint16_t)trailer[0] | ((uint16_t)trailer[1] << 8);
    const uint8_t pagingValue = trailer[2];
    const uint8_t currentBank = pagingValue & 0x07;
    const uint8_t trDosRomPaged = trailer[3];
    const uint8_t remainingBanks = (currentBank == 2 || currentBank == 5) ? 6 : 5;
    const uint32_t expectedSize = SNAPSHOT_FILE_SIZE_48K + 4UL +
                                  (uint32_t)remainingBanks * SNA_128K_BANK_SIZE;

    if (fileSize != expectedSize) {
      Z80Bus::setStackCommand(0xFFFF);
      restoreTemporaryStackBytes(damagedScreenBytes);
      BufferManager::freeToMark(mark);
      showLoadError(pFile, NULL);
      return;
    }
    if (trDosRomPaged != 0) {
      Z80Bus::setStackCommand(0xFFFF);
      restoreTemporaryStackBytes(damagedScreenBytes);
      BufferManager::freeToMark(mark);
      showLoadError(pFile, NULL, F("TR-DOS ROM not supported"));
      return;
    }
     if (!Z80Bus::has128KBanking()) {
      // Z80Bus::pageRam7FFD(0x00);  // test now does this
       Z80Bus::setStackCommand(0xFFFF);
       restoreTemporaryStackBytes(damagedScreenBytes);
       BufferManager::freeToMark(mark);
       showLoadError(pFile, NULL, F("Requires 128K Spectrum"));
       return;
    }

    // Select the snapshot's currently paged bank, but keep paging unlocked
    // and the normal screen selected while transferring. The final write below
    // restores the snapshot's shadow-screen and ROM selection bits.
    const uint8_t workingPagingValue = (pagingValue & 0x10) | currentBank;
    Z80Bus::pageRam7FFD(workingPagingValue);

    regs->Z80Snapshot = true; // 128K SNA stores PC explicitly in its trailer
    regs->pc_lo = (uint8_t)pc;
    regs->pc_hi = (uint8_t)(pc >> 8);

    // Restore banks 5, 2 and the currently paged bank from the standard 48K
    // portion of the file (the first three bytes were saved above).
    if (!pFile->seekSet(sizeof(SNAHeader) + TEMP_STACK_SIZE) ||
        !Z80Bus::transferSnaData(pFile, ZX_SCREEN_ADDRESS_START + TEMP_STACK_SIZE,
                                 ZX_SPECTRUM_48K_TOTAL_MEMORY - TEMP_STACK_SIZE,
                                 ENABLE_LOADING_EFFECTS)) {
      Z80Bus::pageRam7FFD(0x00);
      Z80Bus::setStackCommand(0xFFFF);
      restoreTemporaryStackBytes(damagedScreenBytes);
      BufferManager::freeToMark(mark);
      showLoadError(pFile, NULL);
      return;
    }

    // The five (or six, when bank 2/5 is duplicated in the front section)
    // remaining 16K pages are stored in ascending bank-number order.
    if (!pFile->seekSet(SNA_128K_BANKS_OFFSET)) {
      Z80Bus::pageRam7FFD(0x00);
      Z80Bus::setStackCommand(0xFFFF);
      restoreTemporaryStackBytes(damagedScreenBytes);
      BufferManager::freeToMark(mark);
      showLoadError(pFile, NULL);
      return;
    }

    for (uint8_t bank = 0; bank < 8; ++bank) {
      if (bank == 2 || bank == 5 || bank == currentBank) continue;

      const uint8_t bankPagingValue = (workingPagingValue & 0x10) | bank;
      Z80Bus::pageRam7FFD(bankPagingValue);
      if (!Z80Bus::transferSnaData(pFile, 0xC000, SNA_128K_BANK_SIZE,  ENABLE_LOADING_EFFECTS)) {
        Z80Bus::pageRam7FFD(0x00);
        Z80Bus::setStackCommand(0xFFFF);
        restoreTemporaryStackBytes(damagedScreenBytes);
        BufferManager::freeToMark(mark);
        showLoadError(pFile, NULL);
        return;
      }
    }

    // Restore the exact paging state from the SNA last. This also reinstates
    // the original shadow-screen/ROM selection and honours the snapshot's lock bit.
    Z80Bus::pageRam7FFD(pagingValue);
  }

  launchSnapshot(regs, damagedScreenBytes, mark);
}

// ---------------------
// .Z80 FILE
// ---------------------
void handleZ80File(FatFile* pFile) {
 // Utils::clearScreen(0);

  SnapZ80::Z80HeaderInfo headerInfo;
  uint8_t ver = readZ80Header(pFile, &headerInfo);

  if (ver != Z80_VERSION_UNKNOWN && checkZ80FileValidity(pFile, &headerInfo)) {
    // Setup TEMP STACK before sending snapshot data over
    Z80Bus::setStackCommand(ZX_SCREEN_ADDRESS_START + TEMP_STACK_SIZE);
    uint16_t  mark = BufferManager::getMark();
    Z80Registers* regs = (Z80Registers*)BufferManager::allocate(sizeof(Z80Registers));
    regs->Z80Snapshot = true;

    SnapZ80::convertSendZ80toSNA(pFile, &headerInfo, regs);
    SnapZ80::convertZ80HeaderToSna(&headerInfo.headerV1Data, regs);

    // Easer to scrape first 3 bytes from screen 0x4000, as above .z80 file
    // data sent to convertSendZ80toSNA() is compressed!
    uint8_t damagedScreenBytes[TEMP_STACK_SIZE];
    RequestSendDataPacket pkt(sizeof(damagedScreenBytes),ZX_SCREEN_ADDRESS_START);
    Z80Bus::sendBytes8((uint8_t*)&pkt, sizeof(pkt));  // send request for N bytes of data
    damagedScreenBytes[0] = Z80Bus::get_IO_Byte();
    damagedScreenBytes[1] = Z80Bus::get_IO_Byte();
    damagedScreenBytes[2] = Z80Bus::get_IO_Byte();

    launchSnapshot(regs, damagedScreenBytes, mark);
  } else {
    showLoadError(pFile, &headerInfo);
  }
}

// ---------------------
// .TXT FILE
// ---------------------
void handleTxtFile(FatFile* pFile) {
  constexpr uint8_t charHeight = SmallFont::FNT_HEIGHT + SmallFont::FNT_GAP;
  constexpr uint8_t maxLines = ZX_SCREEN_HEIGHT_PIXELS / charHeight;
  constexpr uint8_t maxChars =
      ZX_SCREEN_WIDTH_PIXELS / SmallFont::FNT_CHAR_PITCH;

  uint16_t mark = BufferManager::getMark();
  char* buf = (char*)BufferManager::allocate(maxChars + 1);

  uint16_t currentPage = 0;
  uint32_t pageStartPos = 0;

  while (true) {
    Utils::clearScreen(COL::BLACK_WHITE);
    pFile->seekSet(pageStartPos);

    uint8_t hi = 0x40;
    uint8_t lo = 0x00;
    for (uint8_t i = 0; i < maxLines; i++) {
      uint8_t len = 0;
      if (pFile->available()) {
        len = Utils::readLineTxt(pFile, buf, maxChars);
        if (!len) {
          buf[0] = ' ';
          len = 1;
        }
      }
      buf[len] = 0;

      Draw::textLine(((uint16_t)hi << 8) | lo, buf);

      //  ZX Spectrum bitmap - Three 2KB blocks (64 scanlines each)
      lo += 0x20;  // overflows back to 0x00
      if (lo == 0)
        hi += 8;  // wrapped past 0xE0 -> next 2 KB block (0x4000->0x4800->0x5000)
    }

    uint32_t nextPos = pFile->curPosition();
    bool canFwd = pFile->available();

    Menu::waitForRelease();
    // Block until button press
    Menu::Button_t btn;
    while ((btn = Menu::getButton()) == Menu::BUTTON_NONE);

    if (btn == Menu::BUTTON_MENU) break;
    if (btn == Menu::BUTTON_ADVANCE && canFwd) {
      pageStartPos = nextPos;
      currentPage++;
    } else if (btn == Menu::BUTTON_BACK && currentPage > 0) {
      currentPage--;
      pageStartPos = 0;  // Re-scan logic
      for (uint16_t p = 0; p < currentPage; p++) {
        pFile->seekSet(pageStartPos);
        for (uint8_t l = 0; l < maxLines; l++) {
          Utils::readLineTxt(pFile, nullptr, maxChars);
        }
        pageStartPos = pFile->curPosition();
      }
    }

    const uint32_t wait = millis() + 350;
    while (Menu::getButton() != Menu::BUTTON_NONE && millis() < wait);
  }

  BufferManager::freeToMark(mark);
  Menu::waitForRelease();
}

void debug() {
  
 //unsigned long start = micros();

   //uint16_t mark = BufferManager::getMark();
 //  uint8_t *fontData = BufferManager::allocate(224+2);     // 32*7

  //// fontData[0] = cmd_addr(CMD_Copy32x7WithFixedStride) >> 8;
  //// fontData[1] = cmd_addr(CMD_Copy32x7WithFixedStride) & 0xff;
  //// fontData[2] = 16384 >> 8;
  //// fontData[3] = 16384 & 0xFF;
  ////  Draw::textLine3("ABCDEFGHIJKLMNOPQSRTUVWXYZ0123456789!()&*%" , fontData);
  ////   Utils::delay16(2000);

//    fontData[0] = cmd_addr(CMD_Copy32x7WithFixedStride) >> 8;
//    fontData[1] = cmd_addr(CMD_Copy32x7WithFixedStride) & 0xff;
//    fontData[2] = 16384 >> 8;
//    fontData[3] = 16384 & 0xFF;
//    for (uint8_t i=0; i<50;i ++) {
//      Draw::textLine3("ABCDEFGHIJKLMNOPQSRTUVWXYZ0123456789!()&*%" , fontData);
//     }
//     BufferManager::freeToMark(mark);

//    unsigned long duration = micros() - start;

//     Utils::clearScreen(COL::BRIGHT_BLACK_WHITE);
//     char _c[8];
//     itoa(duration, _c, 10);
//     Draw::text(0, 0, _c);


//  Utils::delay16(2000);


//     start = micros();
//   for (uint8_t i=0; i<50;i ++) {
//    Draw::textLineOLD(0, "ABCDEFGHIJKLMNOPQSRTUVWXYZ0123456789!()&*%");
//   }

//   duration = micros() - start;

//     Utils::clearScreen(COL::BRIGHT_BLACK_WHITE);    
//     itoa(duration, _c, 10);
//     Draw::text(0, 0, _c);
//  Utils::delay16(5000);

}


// -------------------------------------------------------------------------------------
// *** Some Useful Links ***
// ZX spectrum: https://mdfs.net/Docs/Comp/Spectrum/SpecIO
// Arduino    : https://devboards.info/boards/arduino-nano
//              https://arduino.stackexchange.com/questions/30968/how-do-interrupts-work-on-the-arduino-uno-and-similar-boards
// -------------------------------------------------------------------------------------

// Generate Map file
// >avr-nm -S --size-sort -t d
// C:\Users\Admin\Documents\GitHub\ZX-Spectrum-48k-Arduino-Interface\build.tmp\ZXInterface.ino.elf
// >c:\temp\2.txt

// Temp main code to transpose Adafruit5x7 font data into a 7x5 lookup table
//
// #include <SPI.h>
// #include "src/fatlib/SdFat.h"
// #include "FontData.h"

// SdFat SD;
// File file;

// void setup() {

//   file = SD.open("font_out.txt", O_WRITE | O_CREAT | O_TRUNC);
//   if (!file) {
//     return;
//   }

//   file.println("static const uint8_t __attribute__((progmem))
//   precalced_font5x7[] = {");

//   // Iterate through all 95 characters (0x20 to 0x7E)
//   for (int c = 0; c < 95; c++) {
//     // Read the 5 vertical columns for the current character[cite: 1]
//     uint8_t d0 = pgm_read_byte(&fudged_Adafruit5x7[c * 5 + 0]);
//     uint8_t d1 = pgm_read_byte(&fudged_Adafruit5x7[c * 5 + 1]);
//     uint8_t d2 = pgm_read_byte(&fudged_Adafruit5x7[c * 5 + 2]);
//     uint8_t d3 = pgm_read_byte(&fudged_Adafruit5x7[c * 5 + 3]);
//     uint8_t d4 = pgm_read_byte(&fudged_Adafruit5x7[c * 5 + 4]);

//     file.print("\t");

//     // Generate the 7 horizontal rows
//     for (int r = 0; r < 7; r++) {
//       // The original transposition logic[cite: 1]
//       uint8_t transposedRow =
//           ((d0 & 1) << 4) |
//           ((d1 & 1) << 3) |
//           ((d2 & 1) << 2) |
//           ((d3 & 1) << 1) |
//            (d4 & 1);

//       // Write out in zero-padded hex format
//       file.print("0x");
//       if (transposedRow < 0x10) file.print("0");
//       file.print(transposedRow, HEX);
//       file.print(", ");

//       // Shift down to prepare for the next row[cite: 1]
//       d0 >>= 1; d1 >>= 1; d2 >>= 1; d3 >>= 1; d4 >>= 1;
//     }

//     // Append a comment identifying the character for easy code reading
//     file.print("// '");
//     file.print((char)(c + 0x20));
//     file.println("'");
//   }

//   file.println("};");
//   file.close();
//   Serial.println("Font successfully dumped to SD card!");
// }

// void loop() {
//   // Nothing to do here
// }