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

// -mcall-prologues

// After adding save settings to EEPROM:
//Sketch uses 30400 bytes (98%) of program storage space. Maximum is 30720 bytes.
//Global variables use 1432 bytes (69%) of dynamic memory, leaving 616 bytes for local variables. Maximum is 2048 bytes.

#include <Arduino.h>
#include "Utils.h"
#include "Menu.h"
#include "Draw.h"
#include "BufferManager.h"
#include "Z80Bus.h"
#include "SnapZ80.h"
#include "SnapSNA.h"
#include "Snapshot.h"
#include "PsgPlayer.h"
#include "AySna.h"
#include "pin.h"
#include "Input.h"
#include "Settings.h"

// AY tune prompt is shown after selecting a multi-song .AY file.
int16_t selectAyTune_Blocking(uint16_t songCount, uint16_t defaultSong);
void handleAyStream(FatFile* pFile, int16_t songNumber);

void setup() {
  Settings::load();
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

  // ----------------------------------------------------------------------------------------
  // Interface ROM startup sends 3 HALTs; the first HALT is dealt with above.
  // The next 2 HALTs come with Z80 I/O OUT: 1st 'O' and 2nd 'K'.
  delayMicroseconds(12); // Wait for the above pulse to clear.
  // Is the RAM test switch on? Check for "OK"; block if not found.
  // Note: If "OK" is missing, then the TEST switch redirected the ROM to location 0x2000,
  //       which bypasses the normal interface startup.
  byte b1 = Z80Bus::get_IO_Byte();
  byte b2 = Z80Bus::get_IO_Byte();
  if (b1 != 'O' || b2 != 'K') {
      // Note: We must block the Arduino from talking to the Spectrum Interface,
      //       otherwise it will mess around with the test's 50Hz IM2.
      while (true) { } // Stop here - looks like the RAM test switch is turned ON.
  }
  // ----------------------------------------------------------------------------------------


  // Use stock ROM or 0x2000 activation when select button or fire held at power up
  // note: readJoystick reads the PCB button as INPUT_SELECT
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
      // The diagnostic tests the full 48K of Spectrum RAM (0x4000–0xFFFF) using write/read 
      // patterns. Code runs from ROM and working data is held in Z80 registers. 
      // The stack is forced into ROM space, while the IM2 interrupt handler uses 'EI' and 'HALT'
      // in a loop, jumping back into the display routine rather than returning, effectively
      // discarding each interrupt stack frame. Faults are reported through the screen border/audio.
      uint8_t ResetJmpAddr[2] = {0x20, 0x0};  
      Z80Bus::sendBytes8(ResetJmpAddr, sizeof(ResetJmpAddr));  
      delayMicroseconds(12);  // fudge wait this for now - give PC time to end up at 0x2000
      while (true) { }
    } else {
      // Stock ROM boot - under 4 seconds
      Utils::stockRomBoot_Blocking();  // user pressing select again will exit
    }
  }

  // Display the version + model (remove sd card to view version)
  Utils::clearScreen(COL::CYAN_BLACK);
  Draw::text_P(256 - 24, 192 - 8, F(VERSION));
  if (Z80Bus::has128KBanking()) {
    Draw::text_P(0, 192 - 8, F("128K"));
  } else {
    Draw::text_P(0, 192 - 8, F("48K"));
  }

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
     SnapSNA::load(pFile);
    } else if (strcasecmp(extension, "z80") == 0) {
      SnapZ80::load(pFile);
    } else if (strcasecmp(extension, "psg") == 0) {
      PsgPlayer::play(pFile);
    } else if (strcasecmp(extension, "bmp") == 0) {
      Utils::loadBmpToScreen(*pFile);
      Input::waitForAnyKey();
      Input::waitForRelease();
    }// else if (strcasecmp(extension, "qoi") == 0) {
    //  Utils::loadQoiToScreen(*pFile);
   //   Input::waitForAnyKey();
   //   Input::waitForRelease();
   // }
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
    Z80Bus::transferSnaData(pFile, ZX_SCREEN_ADDRESS_START, ZX_SCREEN_TOTAL_SIZE);
    Input::waitForAnyKey();
  }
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

  Input::waitForRelease();
  while (Z80Bus::getKeyboard() != 0) {
    Utils::delay16(20);
  }

  Utils::clearScreen(COL::BLACK_WHITE);
  Draw::text_P(TITLE_X, TITLE_Y, F("TUNES"));
  Draw::text(TITLE_X + (13*8), TITLE_Y, countText);
  Draw::text_P(INFO_X, INFO_Y, F("Q/A & ENTER=Play"));
  //Draw::text_P(32, EXIT_INFO_Y, F("(NOTE:Interface button exits player)"));

  Input::Command previousKey = Input::Command::None;
  while (true) {
    itoa((int)(selectedSong+1000), selectedText, 10);  // zero-pad hack (&selectedText[1] to use now)
    selectedText[4]='/';
    selectedText[5]='\0';
    Draw::text(TITLE_X+(10*8), TITLE_Y, selectedText+1); // +1 to skip +1000 hack
    Input::Command key = Input::read();

    if (key == Input::Command::None) {
      previousKey = Input::Command::None;
    } else if (key != previousKey) {
      previousKey = key;
      if (key == Input::Command::Back || key == Input::Command::PageDown) {  //Q
        ++selectedSong;
        if (selectedSong > songCount) {
          selectedSong=1;
        }
      } else if (key == Input::Command::Advance || key == Input::Command::PageUp) {  //A
        --selectedSong;
        if (selectedSong == 0) {
          selectedSong = songCount;
        }
      } else if (key == Input::Command::Confirm) {  // ENTER: play the displayed tune
        Input::waitForRelease();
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

void showAyNowPlaying(FatFile* pFile) {
  Utils::clearScreen(COL::BLACK_CYAN);
  Draw::text_P(0, 176-10, F("TUNE:"));
  Draw::text_P(0, 1, F("Exit: PCB Button"));  // skip over first line - will get used/damaged launching AY tune
  constexpr uint8_t NAME_MAX = ZX_SCREEN_WIDTH_PIXELS/ FONT_WIDTH_WITH_GAP;
  uint16_t mark = BufferManager::getMark();
  char* name = (char*)BufferManager::allocate(NAME_MAX + 1);
  if (AySna::getSongName(pFile, name, NAME_MAX + 1)) { 
    Draw::text(0, 176, name);
  }
  BufferManager::freeToMark(mark);
}

// AY is converted and then loaded into Speccy via existing .SNA routines
void handleAyStream(FatFile* pFile, int16_t songNumber) {
  
  Snapshot::setTempStack();
  uint16_t mark = BufferManager::getMark();
  Z80Registers* regs = (Z80Registers*)BufferManager::allocate(sizeof(Z80Registers));
  if (AySna::streamToSpectrum(pFile, regs, songNumber)) {
    showAyNowPlaying(pFile);
    // Nothing was preserved - undo the launchers mess made to the first 3 screen bytes.
    uint8_t blankScreenBytes[Snapshot::TEMP_STACK_SIZE] = {0, 0, 0}; 
    Snapshot::launch(pFile, regs, blankScreenBytes, mark);
  } else {
    BufferManager::freeToMark(mark);
    Z80Bus::setStackCommand(0xFFFF);
    Utils::clearScreen(COL::BLACK_WHITE);
    Draw::text_P(0, 0, F("AY ERROR"));
    Input::waitForAnyKey();
  }
  AySna::stop();
}

// ---------------------
// .TXT FILE
// ---------------------
void handleTxtFile(FatFile* pFile) {
  constexpr uint8_t charHeight = SmallFont::FNT_HEIGHT + SmallFont::FNT_GAP;
  constexpr uint8_t maxLines = ZX_SCREEN_HEIGHT_PIXELS / charHeight;
  constexpr uint8_t maxChars =  ZX_SCREEN_WIDTH_PIXELS / SmallFont::FNT_CHAR_PITCH;

  uint16_t mark = BufferManager::getMark();
  char* buf = (char*)BufferManager::allocate(maxChars + 1);

  uint16_t currentPage = 0;
  uint32_t pageStartPos = 0;

  while (true) {
    Utils::clearScreen(COL::BLACK_WHITE);
    pFile->seekSet(pageStartPos);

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

      Draw::textLineAtRow(i, buf);
    }

    uint32_t nextPos = pFile->curPosition();
    bool canFwd = pFile->available();

        Input::waitForRelease();
    // Block until button press
    Input::Command btn;
    while ((btn = Input::read()) == Input::Command::None);

    if (btn == Input::Command::Confirm) break;
    if (btn == Input::Command::Advance && canFwd) {
      pageStartPos = nextPos;
      currentPage++;
    } else if (btn == Input::Command::Back && currentPage > 0) {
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
    while (Input::read() != Input::Command::None && millis() < wait);
  }

  BufferManager::freeToMark(mark);
  Input::waitForRelease();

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