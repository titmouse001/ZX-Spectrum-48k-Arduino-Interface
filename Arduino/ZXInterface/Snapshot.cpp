#include "Snapshot.h"
#include "Utils.h"
#include "menu.h"
#include "InGamePauseMenu.h"
#include "Draw.h"
#include "BufferManager.h"
#include "Z80Bus.h"
#include "PacketTypes.h"
#include "Pin.h"
#include "Input.h"
#include "Settings.h"

// -------------------------------------------------------------------------------------
// NOTES: Before restoring a snapshot we must relocate the Spectrum's Z80 stack to a safe
// working area (the menu default of 0xFFFF is a bad idea while loading a game).
// We use screen memory at 0x4000:
// - 0x4000 holds the Z80 "jp <patched-start-addr>" bootstrap instruction.  (JP    = [1] byte)
// - 0x4001/02 is reused for temporary 1-deep push/pop.                     (STACK = [2] bytes)
// The load process later sets SP to the game's real stack. We simply sacrifice these
// [3] bytes and patch them back afterwards.
// -------------------------------------------------------------------------------------

namespace {

// Caller owns the allocation
char* allocateDisplayName(FatFile* pFile) {
  char* displayName = (char*)BufferManager::allocate(ZX_FILENAME_MAX_DISPLAY_LEN + 1);
  displayName[0] = '\0';
  pFile->getDisplayName7(displayName, ZX_FILENAME_MAX_DISPLAY_LEN);
  return displayName;
}

// Copy the three saved bytes back into fixed bank 5 (screen start).
void patchTempStackBytes(const uint8_t* damagedScreenBytes) {
  MemoryPacket patchPkt(CMD_Copy, ZX_SCREEN_ADDRESS_START, Snapshot::TEMP_STACK_SIZE);
  Z80Bus::sendBytes8((uint8_t*)&patchPkt, sizeof(patchPkt));
  Z80Bus::sendBytes8((uint8_t*)damagedScreenBytes, Snapshot::TEMP_STACK_SIZE);
}

// Hijack the Z80 and restore the corrupted bytes once the game has launched.
//
// Note: We don't need the extra stage to monitor the Z80's combined /RD and /IORQ lines
// here (see InGamePauseMenu::process), since the game has just been launched from
// executeSnapshot and waits for the next VBL. We should be safe, hopefully still inside the
// 50Hz maskable interrupt routine, as game code doesn't tend to abuse the stack there.
void restoreCorruptedScreenBytes(const uint8_t* damagedScreenBytes) {
  constexpr uint8_t DELAY_US = 25;

  delayMicroseconds(DELAY_US);
  digitalWriteFast(Pin::Z80_NMI, LOW);   // NMI will loop spin for STOCK_ROM -> SNA_ROM swap
  digitalWriteFast(Pin::Z80_NMI, HIGH);
  delayMicroseconds(DELAY_US);           // Allow NMI routine time to reach its idle loop
  //
  // >>>  At this point we are now running the stock ROM  <<<
  //
  Z80Bus::setSnaRom();                   // sna rom takes over loop spin with NOPs
  delayMicroseconds(DELAY_US);           // Wait for Z80 to hit SNA ROM's '.IngameHook'
  Z80Registers* z80Registers = Utils::storeZ80States();

  patchTempStackBytes(damagedScreenBytes);  // !!! Patch the screen RAM we used as working memory !!!

  Utils::restoreZ80States(z80Registers);
  delayMicroseconds(DELAY_US);           // next idle loop so the stock ROM can take control

  // About to restore the stock ROM and continue game
  // We need to put something useful on the output pins for joystick port 0x1F.
  PORTD = Settings::mapJoystickOutput(Utils::readJoystick());

  Z80Bus::setStockRom();                 // again... stock rom escapes the idle loop via its NOPs
  delayMicroseconds(DELAY_US);           // Let the stock rom catch up
}

}  // namespace

namespace Snapshot {

void setTempStack() {
  Z80Bus::setStackCommand(ZX_SCREEN_ADDRESS_START + TEMP_STACK_SIZE);
}

void showLoadError(FatFile* pFile, const __FlashStringHelper* reason) {
  Utils::clearScreen(COL::BLACK_WHITE);
  Utils::clearTopBar(COL::FLASH_RED_WHITE);
  Draw::text_P(0, 0, F("LOAD ERROR"));

  uint16_t mark = BufferManager::getMark();
  char* buf = allocateDisplayName(pFile);
  Draw::text(12 * 6, 0, buf);
  BufferManager::freeToMark(mark);

  if (reason) {
    Draw::text_P(0, 20, reason);
  }
  Input::waitForAnyKey();
}

void abortLoad(FatFile* pFile, const uint8_t* damagedScreenBytes, uint16_t allocMark,
               const __FlashStringHelper* reason) {
  // Used when a load aborts after SP=$4003 but before the game starts. The usual
  // post-launch ROM swap is unnecessary: just copy the saved bytes back into bank 5.
  Z80Bus::setStackCommand(0xFFFF);
  patchTempStackBytes(damagedScreenBytes);
  BufferManager::freeToMark(allocMark);
  showLoadError(pFile, reason);
}

void launch(FatFile* pFile, Z80Registers* regs, const uint8_t* damagedScreenBytes, uint16_t allocMark) {
  Input::waitForRelease();

  uint8_t borderColour = regs->header.borderCol;
  Z80Bus::executeSnapshot(regs);
  restoreCorruptedScreenBytes(damagedScreenBytes);
  BufferManager::freeToMark(allocMark);

  char* gameName = allocateDisplayName(pFile);
  char* ext = strrchr(gameName, '.');
  if (ext != nullptr) {
    *ext = '\0';
  }

  InGamePauseMenu::InGameMenuLoop_Blocking(borderColour, gameName);
  BufferManager::freeToMark(allocMark);  // releases gameName
  Z80Bus::setSnaRom();
  // Return the launcher to its default bank after exiting a game. Keep paging
  // enabled so another 128K SNA can be loaded without a hardware reset.
  // If the snapshot set 7FFD bit 5, the Spectrum itself ignores this write.
  Z80Bus::pageRam7FFD(0x00);
}

}  // namespace Snapshot
