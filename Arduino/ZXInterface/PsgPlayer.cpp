#include <Arduino.h>
#include <string.h>

#include "PsgPlayer.h"
#include "Z80Bus.h"
#include "BufferManager.h"
#include "Utils.h"
#include "Menu.h"
#include "Draw.h"
#include "Constants.h"
#include "Input.h"

// -----------------------------------------------------------------------------
// Timing: why the Z80 ISR does not re-enable interrupts.
//
// After psg_exchange() returns, the Arduino is idle until the next 50Hz refill
// request when the SD card read as the Z80's busy playing the frame just delivered.
//
// The Z80 side is deliberately asymmetric:
//   - psg_isr plays PSG frame and does NOT 'EI' before 'RETI' (Interrupts stay disabled).
//   - psg_loop does 'EI' itself, then spins on psg_frame until the next 50Hz ISR sets it.
//
// Why defer the EI? The Arduino treats "HALT line low" as the refill signal.
// If the ISR re-enabled interrupts normally, a later idle 'HALT' would
// look identical to the Arduino - it couldn't tell "waiting for a tick" from "send data", 
// and would deadlock the first time it missed the short INT pulse.  Keeping interrupts off
// while in the ISR only HALT goes low inside psg_exchange refil.
//
// 50hz Refill handshake:
//   Arduino waits for:
//     Z80 -> OUT tail    ; ring read index (what the ISR has consumed)
//     Z80 -> OUT status  ; bit0 = ENTER held (quit signal)
//   Arduino sends:
//     IN  count          ; 0..254 = number of bytes that follow, 0xFF = quit
//     IN  data…          ; number of bytes (**MUST BE** whole PSG frames)
//
// -----------------------------------------------------------------------------

namespace {

// PSG_PLAY = ORG $2800 in psg_player.asm.
constexpr uint8_t PSG_ENTRY_HI = 0x28;
constexpr uint8_t PSG_ENTRY_LO = 0x00;

constexpr uint8_t PSG_EOI  = 0xFF;   // end of frame
constexpr uint8_t PSG_MULTI = 0xFE;  // [0xFE][n] end of frame + skip n*4 frames
constexpr uint8_t PSG_EOM  = 0xFD;   // end of music

constexpr uint8_t PSG_QUIT      = 0xFF;  // "count" value that tells the Z80 to leave
constexpr uint8_t PSG_MAX_BURST = 254;   // 256 byte ring - 1 (full/empty) - 1 (quit marker)

constexpr uint8_t PSG_HEADER_SIZE = 16;  // optional "PSG" + 0x1A + 12 bytes

// Local read-ahead.  A frame is at most 14 register pairs + EOI = 29 bytes
// (31 with a multi-EOI), so a low-water mark of 64 always leaves a complete frame.
constexpr uint8_t STAGE_SIZE      = 128;
constexpr uint8_t STAGE_LOW_WATER = 64;

constexpr uint8_t QUIT_JOY_MASK = 0x10 | 0x40;  // same select/fire bits Menu::getButton uses

uint8_t*  stage;           // read-ahead buffer
uint8_t   stagePos;        // next byte to send
uint8_t   stageLen;        // valid bytes
uint8_t   ringHead;        // mirrors the Z80's write index (8 bit wrap, like the ring)
uint32_t  payloadStart;    // 0 or 16
bool      justRewound;
bool      noMoreData;

// Size of the complete PSG frame at p, or 0 if the frame is not complete yet
// (or p starts with an EOM, which the caller drops).
// An EOM that terminates a frame that already has register writes is turned into
// an EOI so the Z80 still sees that frame end.
uint8_t scanFrame(uint8_t* p, uint8_t avail) {
  uint8_t i = 0;
  while (i < avail) {
    const uint8_t b = p[i];
    if (b == PSG_EOI) return i + 1;
    if (b == PSG_MULTI) return (i + 1 < avail) ? (i + 2) : 0;
    if (b == PSG_EOM) {  // ignore end menu keep going  (add pause ?)
      if (i == 0) return 0;
      p[i] = PSG_EOI;
      return i + 1;
    }
    i += 2;                       // register + value
  }
  return 0;
}

// Top up the read-ahead.  At end of file the file is rewound, so the tune loops
// seamlessly (the stage is one continuous stream across the loop point).
void refill(FatFile* f) {
  while (!noMoreData && (uint8_t)(stageLen - stagePos) < STAGE_LOW_WATER) {
    if (stagePos) {
      memmove(stage, stage + stagePos, stageLen - stagePos);
      stageLen -= stagePos;
      stagePos = 0;
    }
    const int got = f->read(stage + stageLen, STAGE_SIZE - stageLen);
    if (got > 0) {
      stageLen += (uint8_t)got;
      justRewound = false;
    } else {
      if (justRewound) { noMoreData = true; break; }  // empty/unreadable payload
      f->seekSet(payloadStart);
      justRewound = true;
    }
  }
}

// Collect whole frames from the stage, no more than maxBytes.  Returns the
// number of bytes (starting at stage[stagePos]) that can be sent.
uint8_t buildBurst(uint8_t maxBytes) {
  // EOM at a frame boundary is the loop point - nothing to send for it
  while (stagePos < stageLen && stage[stagePos] == PSG_EOM) stagePos++;

  uint8_t n = 0;
  for (;;) {
    const uint8_t fl = scanFrame(stage + stagePos + n, stageLen - stagePos - n);
    if (fl == 0 || (uint16_t)n + fl > maxBytes) break;
    n += fl;
  }
  return n;
}

// One exchange with the Z80.  Returns false once we have told it to quit.
bool serviceZ80() {
  const uint8_t tail   = Z80Bus::get_IO_Byte();
  const uint8_t status = Z80Bus::get_IO_Byte();

  if ((status & 0x01) || (Utils::readJoystick() & QUIT_JOY_MASK)) {
    uint8_t quit = PSG_QUIT;
    Z80Bus::sendBytes8(&quit, 1);
    return false;
  }

  const uint8_t freeSlots = (uint8_t)(tail - ringHead - 1);   // 0..255, wraps like the ring
  uint8_t n = 0;
  if (freeSlots) {
    n = buildBurst(freeSlots < PSG_MAX_BURST ? freeSlots : PSG_MAX_BURST);
  }

  Z80Bus::sendBytes8(&n, 1);
  if (n) {
    Z80Bus::sendBytes8(stage + stagePos, n);
    stagePos += n;
    ringHead += n;
  }
  return true;
}

}  // namespace


void PsgPlayer::play(FatFile* pFile) {
  // ---- optional 16 byte "PSG" 0x1A header -------------------------------------
  uint8_t hdr[4];
  payloadStart = 0;
  pFile->seekSet(0);
  if (pFile->read(hdr, sizeof(hdr)) == (int)sizeof(hdr) &&
      hdr[0] == 'P' && hdr[1] == 'S' && hdr[2] == 'G' && hdr[3] == 0x1A) {
    payloadStart = PSG_HEADER_SIZE;
  }
  if (pFile->fileSize() <= payloadStart) return;
  pFile->seekSet(payloadStart);

  // ---- screen -----------------------------------------------------------------
  Utils::clearScreen(COL::BLACK_WHITE);
  {
    const uint16_t nameMark = BufferManager::getMark();
    char* name = (char*)BufferManager::allocate(ZX_FILENAME_MAX_DISPLAY_LEN + 1);
    pFile->getDisplayName7(name, ZX_FILENAME_MAX_DISPLAY_LEN);
    Draw::text_P(0, 0, F("Playing:"));
    Draw::text(9 * 6, 0, name);
    BufferManager::freeToMark(nameMark);
  }
  Draw::text_P(0, 20, F("SPACE to pause"));
  Draw::text_P(0, 28, F("ENTER/FIRE to exit"));
  {
    // Channel labels under the VU bars (bars are drawn by the Z80, see VU_* in psg_player.asm:
    // 6 cells wide, columns 5, 13 and 21, centred at pixels 64, 128 and 192; row 22 = y 176).
    char label[2] = { 'A', 0 };
    for (uint8_t ch = 0; ch < 3; ch++, label[0]++) {
      Draw::text(61 + ch * 64, 176, label);
    }
  }
  Input::waitForRelease();      // the key/button that launched us must be let go first

  // ---- prime the read-ahead ---------------------------------------------------
  const uint16_t mark = BufferManager::getMark();
  stage        = BufferManager::allocate(STAGE_SIZE);
  stagePos     = 0;
  stageLen     = 0;
  ringHead     = 0;                // the Z80 resets its indices to 0 on entry
  justRewound  = false;
  noMoreData   = false;
  refill(pFile);

  if (stageLen != 0) {
    // ---- hand the Z80 over to the player ----------------------------------------
    uint8_t entry[2] = { PSG_ENTRY_HI, PSG_ENTRY_LO };
    Z80Bus::sendBytes8(entry, sizeof(entry));

    for (;;) {
      Z80Bus::waitHalt_syncWithZ80();     // Z80 asks for a refill once per 50Hz frame
      if (!serviceZ80()) break;
      refill(pFile);                      // SD work while the Z80 plays the next frame
    }
  }

  BufferManager::freeToMark(mark);
  Input::waitForRelease();      // don't let the exit press select something in the menu
}
