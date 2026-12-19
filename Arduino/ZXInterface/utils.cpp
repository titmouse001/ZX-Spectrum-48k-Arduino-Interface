#include "utils.h"
#include "Z80Bus.h"

#include "draw.h"
#include "SdCardSupport.h"
#include "BufferManager.h"
#include "z80bus.h"
#include "Input.h"
#include "PacketTypes.h"
#include "pin.h"
#include "constants.h"
#include "Settings.h"
#include "bmp.h"
//#include "QOI.h"


void Utils::playClick() {
  if (!Settings::get().uiSounds) return;
  PlayClick playClick;
  Z80Bus::sendBytes8((uint8_t*)&playClick, sizeof(PlayClick));
}

void Utils::clearScreen(uint8_t col) {
  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START, ZX_SCREEN_ATTR_SIZE, col);
  //Z80Bus::sendFillCommand(ZX_SCREEN_ADDRESS_START, ZX_SCREEN_BITMAP_SIZE, 0);
  ClearScreenBitmap pktBitmap;
  Z80Bus::sendBytes8((uint8_t*)&pktBitmap, sizeof(ClearScreenBitmap));
}

// DB9 joystick input -> Kempston output (Atari-style DB9 joystick pinout):
// 1. A compatible 9-pin DB9 joystick/controller is sampled by the Arduino via a 74HC165.
// 2. The Arduino reads the controller.
// 3. The interface sends to the Spectrum as Kempston joystick data.
// 4. A 74HC32 decodes the Kempston port access; a 74HC245D drives the Z80 data bus and
//    remains tri-stated when the Spectrum is not reading the joystick port.

//__attribute__((optimize("-Ofast")))
uint8_t Utils::readJoystick() {
  digitalWriteFast(Pin::ShiftRegLatchPin, LOW);   // snapshot joystick
  delayMicroseconds(1);                           // let the latch IC complete
  digitalWriteFast(Pin::ShiftRegLatchPin, HIGH);  // Enable shifting + 1st bit now available

  uint8_t data = 0;
  for (uint8_t i = 0; i < 8; i++) {
    data <<= 1;
    digitalWriteFast(Pin::ShiftRegClockPin, LOW);
    if (digitalReadFast(Pin::ShiftRegDataPin)) {  // get serial data
      data |= 1;
    }
    digitalWriteFast(Pin::ShiftRegClockPin, HIGH);  // next bit
  }
  return data;  // bits "XsfFUDLR"
  // bit 0 to 7: Right,Left,Down,Up,Fire1,Fire2, Select (PCB button) and last bit is not used.
}

void Utils::setupJoystick() {
  // Setup pins for "74HC165" shift register
  pinModeFast(Pin::ShiftRegDataPin, INPUT);
  pinModeFast(Pin::ShiftRegLatchPin, OUTPUT);
  pinModeFast(Pin::ShiftRegClockPin, OUTPUT);
}

// before refactor
//Sketch uses 28056 bytes (91%) of program storage space. Maximum is 30720 bytes.
//Global variables use 1384 bytes (67%) of dynamic memory, leaving 664 bytes for local variables. Maximum is 2048 bytes.
// using table:
//Sketch uses 27918 bytes (90%) of program storage space. Maximum is 30720 bytes.
//Global variables use 1384 bytes (67%) of dynamic memory, leaving 664 bytes for local variables. Maximum is 2048 bytes.

// Internal working order to match the Z80 side (SnaLauncher.asm not the actual 48K SNA Header)
#define SNA_OFS(field) offsetof(SNAHeader, field)
// Sent by '.IngameHook_SaveState' / '.SendRegs' (reg R is not sent, see below):
static const uint8_t STORE_ORDER[] PROGMEM = {
  SNA_OFS(a), SNA_OFS(b), SNA_OFS(c), SNA_OFS(d), SNA_OFS(e), SNA_OFS(h), SNA_OFS(l),
  SNA_OFS(sp_hi), SNA_OFS(sp_lo), SNA_OFS(i), SNA_OFS(iff2), SNA_OFS(f),
  SNA_OFS(ixh), SNA_OFS(ixl), SNA_OFS(iyh), SNA_OFS(iyl),
  SNA_OFS(a_prime), SNA_OFS(b_prime), SNA_OFS(c_prime), SNA_OFS(f_prime),
  SNA_OFS(d_prime), SNA_OFS(e_prime), SNA_OFS(h_prime), SNA_OFS(l_prime)
};
// Expected by '.restoreInGameState' (reg R is skipped: it is hard coded as 127 in storeZ80States):
static const uint8_t RESTORE_ORDER[] PROGMEM = {
  SNA_OFS(sp_hi), SNA_OFS(sp_lo), SNA_OFS(b), SNA_OFS(c), SNA_OFS(h), SNA_OFS(l), SNA_OFS(i),
  SNA_OFS(ixh), SNA_OFS(ixl), SNA_OFS(iyh), SNA_OFS(iyl),
  SNA_OFS(b_prime), SNA_OFS(c_prime), SNA_OFS(f_prime), SNA_OFS(d_prime),
  SNA_OFS(e_prime), SNA_OFS(h_prime), SNA_OFS(l_prime), SNA_OFS(a_prime),
  SNA_OFS(iff2), SNA_OFS(f), SNA_OFS(d), SNA_OFS(e), SNA_OFS(a)
};

// Internal storage for storing Z80 states (not part of the SNA header format).
Z80Registers* Utils::storeZ80States() {
  uint16_t mark = BufferManager::getMark();
  Z80Registers* regs = (Z80Registers*)BufferManager::allocate(sizeof(Z80Registers));

  SNAHeader* sna = &regs->header;   // uses Z80 side order 
  uint8_t* snaBytes = (uint8_t*)sna; 
  for (uint8_t i = 0; i < sizeof(STORE_ORDER); i++) {
    snaBytes[pgm_read_byte(&STORE_ORDER[i])] = Z80Bus::get_IO_Byte();
  }
  sna->r = 127; // memory refresh register - just picking a number as sould not matter
  sna->borderCol = COL::RED;  // red to stand out if this failes as will be overwritten later
  // 0x3f is the Speccys default ROM's startup
  // Anything other then 99% chance the games uses IM2 (i.e. it's something like i==0xfe)
  sna->im = (sna->i == 0x3f) ? 1 : 2;

  regs->AllocMark = mark;
  return regs;
}

// Internal storage for restoring Z80 states (not part of the SNA header format).
void Utils::restoreZ80States(Z80Registers* regs) {
  
  SNAHeader* sna = &regs->header;

  // 0x04AA: Z80 code jumps to '.restoreInGameState', then enters an idle loop. 
  // This allows time for the ROM to swap back to the stock ROM and begin the restore process.
  uint8_t addr0x04AA[] = { 0x04, 0xAA };  // jump to address
  Z80Bus::sendBytes8(addr0x04AA, sizeof(addr0x04AA));

  uint8_t* snaBytes = (uint8_t*)sna;
  for (uint8_t i = 0; i < sizeof(RESTORE_ORDER); i++) {
    Z80Bus::sendByte(&snaBytes[pgm_read_byte(&RESTORE_ORDER[i])]);
  }

  BufferManager::freeToMark(regs->AllocMark);
}

void Utils::saveMemory(const char* filename, uint16_t address, uint16_t size) {

  FatFile& file = SdCardSupport::closeFile();

  while (!file.open(filename, O_CREAT | O_WRONLY | O_TRUNC)) {
    // Can't warn user here - we are in the middle of storing memory!!!
    while (!SdCardSupport::init()) {
      Utils::delay16(20);
    }  // worst case - sd card removed, full reset needed.
  }

  streamZ80ToFile(file, address, size );
  file.close();
}

bool Utils::loadMemory(const char* filename, uint16_t address, uint16_t size) {
  FatFile& file = SdCardSupport::closeFile();

  if (!file.open(filename, O_READ)) {
    return false;
  }
  const bool ok = Z80Bus::transferSnaData(&file, address, size);
  file.close();
  return ok;
}

// ---------------------
// .TXT FILE - Support
// ---------------------
//__attribute__((optimize("-Ofast")))
//Sketch uses 28068 bytes (91%) of program storage space. Maximum is 30720 bytes.
//Sketch uses 27680 bytes (90%) of program storage space. Maximum is 30720 bytes.
uint16_t Utils::readLineTxt(FatFile* f, char* buf, uint16_t maxChars) {
  uint16_t i = 0;
  uint8_t c;
  while (i < maxChars) {
    if (f->read(&c, 1) <= 0) break;  // EOF
    if (c >= 32 && c <= 126) {
      if (buf) {
        buf[i] = c;
      }
      i++;
      continue;
    }
    if (c == 0) continue;
    if (c == '\n') break;
    if (c == '\r') {
      if (f->peek() == '\n') f->read();
      break;
    }
  }
  return i;
}

// Sketch uses 28636 bytes (93%) 
// static const char hexDigits[] = "0123456789ABCDEF";  

// Sketch uses 28560 bytes (92%) 
static char getHex(uint8_t n) { n &= 15; return n + (n < 10 ? '0' : 'A' - 10); }

void Utils::viewSpeccyMemory() {
  constexpr uint8_t MAX_CHARS_PER_LINE = 38;  // max 42 chars;  // (256pixels/6)
  constexpr uint8_t HEX_TO_SHOW_PER_LINE = 8;
  uint16_t currentBaseAddr = 0x5B00;  // start of program mem
  uint16_t mark = BufferManager::getMark();
  char* lineBuffer = (char*)BufferManager::allocate(MAX_CHARS_PER_LINE + 1);  // 0 to 38

  // layout: "XXXX: XX XX XX XX XX XX XX XX ........"
  memset(lineBuffer, ' ', MAX_CHARS_PER_LINE);
  lineBuffer[4] = ':';
  lineBuffer[MAX_CHARS_PER_LINE] = '\0';

  // Packet buffer (4-byte header + font payload)
  uint8_t* workingArea = BufferManager::allocate(4 + 224);
  // Send packet header with data
  const uint16_t commandAddr = cmd_addr(CMD_Copy32x7WithFixedStride);
  workingArea[0] = (uint8_t)(commandAddr >> 8);
  workingArea[1] = (uint8_t)(commandAddr);

  // ------------------------------------------------------
  Input::Command lastBtn = Input::Command::None;
  bool buttonHeld = false;
  uint32_t lastPress = 0;
  uint32_t lastHold = 0;
  uint32_t repeatDelay = MAX_REPEAT_KEY_DELAY;
  // ------------------------------------------------------

  while (true) {
    uint16_t tempBaseAddr = currentBaseAddr;
    for (uint16_t i = 0; i < ZX_SCREEN_HEIGHT_BYTES; i++) {
      uint8_t pos = 0;
      // Use 6 chars for formatting address i.e. "AEFF: "
      lineBuffer[0] = getHex((tempBaseAddr >> 12) & 0x0F);
      lineBuffer[1] = getHex((tempBaseAddr >> 8) & 0x0F);
      lineBuffer[2] = getHex((tempBaseAddr >> 4) & 0x0F);
      lineBuffer[3] = getHex((tempBaseAddr & 0x0F));
      pos += 2;  // skip pre filled

      // ASK FOR 8 BYTES
      RequestSendDataPacket pkt(HEX_TO_SHOW_PER_LINE, tempBaseAddr);
      Z80Bus::sendBytes8((uint8_t*)&pkt, sizeof(RequestSendDataPacket));

      uint8_t hexPos = 6;  // start of hex field (after "XXXX: ")
      for (uint8_t k = 0; k < HEX_TO_SHOW_PER_LINE; ++k) {
        uint8_t b = Z80Bus::get_IO_Byte();
        // hex pair + space e.g. ("1B ")
        lineBuffer[hexPos] = getHex((b >> 4) & 0x0f);
        lineBuffer[hexPos + 1] = getHex((b & 0x0F));
        hexPos += 3;

        // ASCII on the far right, "." for unknown
        lineBuffer[6 + (3 * HEX_TO_SHOW_PER_LINE) + k] = (b >= 32 && b <= 126) ? b : '.';
      }
      Draw::textLine(lineBuffer, workingArea, i);   // i = text row 0..23
      tempBaseAddr += HEX_TO_SHOW_PER_LINE;
    }

    while (true) {
      Input::Command btn = Input::read();

      if (btn == Input::Command::None) {
        lastBtn = Input::Command::None;
        buttonHeld = false;
        repeatDelay = MAX_REPEAT_KEY_DELAY;
        continue;
      }

      bool clicked = false;
      if (btn != lastBtn) {
        Utils::playClick();
        clicked = true;
      }
      lastBtn = btn;

      if (btn == Input::Command::Confirm) {
        Input::waitForRelease();
        BufferManager::freeToMark(mark);  // frees both allocs
        return;
      }

      const uint32_t now = millis();
      if (buttonHeld && (now - lastHold >= repeatDelay)) {
        repeatDelay = (repeatDelay > MIN_REPEAT_KEY_DELAY)
                          ? repeatDelay - ADJUST_REPEAT_KEY_DELAY
                          : MIN_REPEAT_KEY_DELAY;
        lastHold = now;
      }
      if (!buttonHeld || (now - lastPress >= repeatDelay)) {
        bool acted = false;

        if (btn == Input::Command::Advance) {
          currentBaseAddr += ZX_SCREEN_HEIGHT_PIXELS;  // 8 * 24;
          if (currentBaseAddr > 0xFFFF - ZX_SCREEN_HEIGHT_PIXELS) {
            // wrap - but land nicely so we end on 0xFFF8 (start here on 0xFF40)
            currentBaseAddr = 0xFFFF - (ZX_SCREEN_HEIGHT_PIXELS - 1);
          }
          acted = true;
        } else if (btn == Input::Command::Back) {
          // wraps
          currentBaseAddr -= ZX_SCREEN_HEIGHT_PIXELS;  // 8 * 24;
          acted = true;
        }

        if (acted) {
          if (!clicked) { 
            Utils::playClick();  
          }
          buttonHeld = true;
          lastPress  = now;
          lastHold   = now;
          break;  // Redraw
        }
      }
    }
  }
}

void Utils::stockRomBoot_Blocking() {

  uint8_t ResetJmpAddr[2] = {0,0};
  Z80Bus::sendBytes8(ResetJmpAddr, sizeof(ResetJmpAddr));  
  delayMicroseconds(12);  // fudge wait this for now - give PC time to end up at 0x0000
  Z80Bus::setStockRom();

  
  while (true) {
    // // Allow the user to return back to the game loader screen.
    // if (Utils::readJoystick() & INPUT_SELECT) {
    //   Z80Bus::setSnaRom();
    //   while ((Utils::readJoystick() & INPUT_SELECT) != 0) { }
    //   break; // continue with Sna loader ROM
    // }
  }
}

void Utils::waitForSDCard_Blocking(bool clearScreen) {
  if (clearScreen) {
      Utils::clearScreen(COL::BLACK_WHITE); 
  }
  boolean doText = true;
  if (!SdCardSupport::init()) { 
    if (doText) {
      doText = false;
      Draw::text_P(80, 90, F("NO SD CARD"));
    }
    do { 
      Utils::delay16(20);
    } while (!SdCardSupport::init()); 
    Utils::clearScreen(COL::BLACK_WHITE);
    Utils::delay16(650);   // Grace period for card to be seated solid in the reader
  }
}

void Utils::show5VoltRailStatus() {
  //constexpr uint16_t VOLTAGE_OK_MIN = 4850;    // 4.85V
  //constexpr uint16_t VOLTAGE_OK_MAX = 5150;    // 5.15V
  //constexpr uint16_t VOLTAGE_WARN_MIN = 4750;  // 4.75V
  //constexpr uint16_t VOLTAGE_WARN_MAX = 5250;  // 5.25V

  static uint32_t filtered_vcc = 5000;  // 5.00V

  // ADC Read / Measure voltage - Nano's internal reference is around 1.1V
  ADMUX = _BV(REFS0) | _BV(MUX3) | _BV(MUX2) | _BV(MUX1);
  ADCSRA |= _BV(ADSC);
  while (bit_is_set(ADCSRA, ADSC));

  //Sketch uses 28340 bytes (92%)
  //uint32_t raw_adc = ADCW;
  //uint32_t raw_vcc = 1105920 / raw_adc;
  
  // Sketch uses 28312 bytes (92%) of
  const uint16_t raw = ADCW;
  const uint16_t raw_vcc = ((34560u / raw) << 5) + (((34560u % raw) << 5) / raw);  // = 1105920/raw
  
  filtered_vcc = filtered_vcc - (filtered_vcc >> 6) + raw_vcc;
  uint16_t display_vcc = filtered_vcc >> 6;
  char voltageStr[] = { //'V','o','l','t','a','g','e',':',
                        static_cast<char>('0' + (display_vcc / 1000)),
                        '.',
                        static_cast<char>('0' + ((display_vcc % 1000) / 100)),
                        static_cast<char>('0' + ((display_vcc % 100) / 10)),
                        ' ','V','o','l','t','s',
                        '\0'};

  Z80Bus::sendFillCommand( ZX_SCREEN_ATTR_ADDRESS_START + 32 - sizeof(voltageStr) + (((192-8)/8)*32), sizeof(voltageStr), COL::BLUE_WHITE);
  Draw::text(256-(6*sizeof(voltageStr)), 192-8, voltageStr);  // top right corner
}

void Utils::delay16(uint16_t ms) {
    const uint32_t start = millis();
    while ((uint16_t)(millis() - start) < ms) {  }
}

// Screen Address (16-bit): starting at 16384 (0x4000, %0100000000000000)
// +---+---+---+---+---+---+---+---+ +---+---+---+---+---+---+---+---+
// |15 |14 |13 |12 |11 |10 | 9 | 8 | | 7 | 6 | 5 | 4 | 3 | 2 | 1 | 0 |
// +---+---+---+---+---+---+---+---+ +---+---+---+---+---+---+---+---+
// | 0 | 1 | 0 |   TT  |    SSS    | |    RRR    |       CCCCC       |
// +---+---+---+---+---+---+---+---+ +---+---+---+---+---+---+---+---+
// \___________ High Byte _________/ \___________ Low Byte _________/
//
// TT = Screen third (0–2)
// SSS = Pixel row within character line (0–7)
// RRR = Character row within third (0–7)
// CCCCC = Character column (0–31)

uint16_t Utils::zx_spectrum_screen_address(uint8_t x, uint8_t y) {
    uint8_t addr_high = 0x40 | ((y >> 3) & 0x18) | (y & 0x07);
    uint8_t addr_low = ((y & 0x38) << 2) | (x >> 3);
    return (static_cast<uint16_t>(addr_high) << 8) | addr_low;
}

// uint16_t Utils::zx_spectrum_screen_address(uint8_t y) {
//     uint8_t addr_high = 0x40 | ((y >> 3) & 0x18) | (y & 0x07);
//     uint8_t addr_low = ((y & 0x38) << 2) ;
//     return (static_cast<uint16_t>(addr_high) << 8) | addr_low;
// }
uint16_t Utils::zx_spectrum_screen_address(uint8_t y) {
    uint8_t hi = 0x40 | ((y & 0xC0) >> 3) | (y & 0x07);
    uint8_t lo = (y & 0x38) << 2;
    return (static_cast<uint16_t>(hi) << 8) | static_cast<uint16_t>(lo) ;
}

void Utils::clearTopBar(uint8_t col) {
  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START, ZX_SCREEN_WIDTH_BYTES,col);
  for (uint8_t i = 0; i < 8; i++) {
    Z80Bus::sendFillCommand(Utils::zx_spectrum_screen_address(0, i), ZX_SCREEN_WIDTH_BYTES, 0);
  }
}

void Utils::streamZ80ToFile(FatFile& f, uint16_t addr, uint16_t size) {
  Z80Bus::beginBulkRead(addr, size);
  while (size--) f.write(Z80Bus::bulkReadByte());
  Z80Bus::endBulkRead();
}

// optimsed for 256x192 only (1bit) 
//__attribute__((optimize("-Ofast")))  // with adds another 682 bytes
bool Utils::loadBmpToScreen(FatFile& file) {

//  const uint32_t start = millis();

  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START, ZX_SCREEN_ATTR_SIZE, COL::WHITE_BLACK);
  
  uint16_t mark = BufferManager::getMark();
  BmpHeader* hdr = reinterpret_cast<BmpHeader*>(BufferManager::allocate(sizeof(BmpHeader)));
  file.read(reinterpret_cast<uint8_t*>(hdr), sizeof(BmpHeader));
  const uint32_t dataOffset = hdr->file.bfOffBits;
  const int32_t  height     = hdr->info.biHeight;
  
  // uint16_t mark = BufferManager::getMark();
  // uint8_t* hdr = (uint8_t*)BufferManager::allocate(54);
  // //uint8_t hdr[54]; 

  //file.read(hdr, 54);                // read BITMAPFILEHEADER + BITMAPINFOHEADER
  //uint32_t dataOffset = *(uint32_t*)&hdr[10];
  //int32_t  height     = *(int32_t*)&hdr[22];
  // HARD FUDGE : width is always 256, bitCnt is always 1
  file.seekSet(dataOffset);   // skip palette/header bytes

  constexpr uint8_t ROW_BYTES = 32;  // 256/8
  uint8_t row[ROW_BYTES];
  bool bottomUp = (height > 0);

  Copy32Packet packet{};
  for (uint8_t y = 0; y < 192; y++) {
    file.read(row, ROW_BYTES);
    const uint8_t imgY = bottomUp ? static_cast<uint8_t>(191 - y) : y;
    const uint16_t zxAddr = zx_spectrum_screen_address(imgY);
    packet.dest_addr_high = static_cast<uint8_t>(zxAddr >> 8);
    packet.dest_addr_low  = static_cast<uint8_t>(zxAddr & 0xFF);
    Z80Bus::sendBytes8(reinterpret_cast<uint8_t*>(&packet), sizeof(packet));
    Z80Bus::sendBytes8(row, ROW_BYTES);
  }

  file.close();
  BufferManager::freeToMark(mark);
  // was "188" now "155"
//  uint32_t duration = millis() - start; 
//  char _c[8];
//  itoa(duration, _c, 10);
//  Draw::text(0, 0, _c);
  return true;
}





  // ======================
  // ARCHIVED CODE SECTION:
  // ======================

  // The 1-bit HALT-pulse protocol has been replaced as I've added additional
  // supporting hardware to the curcuit design allowing the OUT instruction to
  // be used instead.
  //
  // The HALT-pulse method is actually quite impressive - it's surprising how
  // well it works. It’s probably a bulletproof poor mans out method, since the
  // pulse timing makes it far less likely to be affected by interference - as
  // HALT stays active long enough to ride through most real-world noise.

  // // get16bitPulseValue: Used to get the command functions (addresses) from
  // the speccy.
  // // The speccy broadcasts all the functions at power up.
  // // uint16_t Utils::get16bitPulseValue() {
  // //   constexpr uint16_t BIT_TIMEOUT_US  = 70; //120+20;
  // //   uint16_t value = 0;
  // //   for (uint8_t i = 0; i < 16; i++) { // 16 bits, 2 bytes
  // //     uint8_t pulseCount = 0;
  // //     uint32_t lastPulseTime = 0;
  // //     while (1) {
  // //       // Service current HALT if active
  // //       if (digitalReadFast(Pin::Z80_HALT) == 0) {  // Waits for Z80 HALT
  // line to go HIGH
  // //         // Pulse the Z80's /NMI line: LOW -> HIGH to un-halt the CPU.
  // //         // digitalWriteFast(Pin::Z80_NMI, LOW);
  // //         // digitalWriteFast(Pin::Z80_NMI, HIGH);
  // //         Z80Bus::triggerZ80NMI();
  // //         pulseCount++;
  // //         lastPulseTime = micros();  // reset timer, allow another pulse
  // to be sampled
  // //       }
  // //       // Detect end marker delay at end of each single bit
  // //       if ((pulseCount > 0) && ((micros() - lastPulseTime) >
  // BIT_TIMEOUT_US )) {
  // //         break;
  // //       }
  // //     }
  // //     if (pulseCount == 2) {  // collect set bit
  // //       value += 1 << (15 - i);
  // //     }
  // //   }
  // //   return value;
  // // }

  // // uint8_t Utils::get8bitPulseValue_NO_LONGER_USED() {
  // //   constexpr uint16_t BIT_TIMEOUT_US  = 25; // 70; //120+20;
  // //   uint8_t value = 0;
  // //   for (uint8_t i = 0; i < 8; i++) { // 8 bits
  // //     uint8_t pulseCount = 0;
  // //     uint32_t lastPulseTime = 0;
  // //     while (1) {
  // //       // Service current HALT if active
  // //       if (digitalReadFast(Pin::Z80_HALT) == 0) {  // Waits for Z80 HALT
  // line to go HIGH
  // //         // Pulse the Z80's /NMI line: LOW -> HIGH to un-halt the CPU.
  // // //        digitalWriteFast(Pin::Z80_NMI, LOW);
  // // //        digitalWriteFast(Pin::Z80_NMI, HIGH);
  // //         Z80Bus::triggerZ80NMI();
  // //         pulseCount++;
  // //         lastPulseTime = micros();  // reset timer, allow another pulse
  // to be sampled
  // //       }
  // //       // Detect end marker delay at end of each single bit
  // //       if ((pulseCount > 0) && ((micros() - lastPulseTime) >
  // BIT_TIMEOUT_US )) {
  // //         break;
  // //       }
  // //     }
  // //     if (pulseCount == 2) {  // collect set bit
  // //       value += 1 << (7 - i);
  // //     }
  // //   }
  // //   return value;
  // // }

  // ========================

  // Not used ...
  //
  // __attribute__((optimize("-Ofast")))
  // void joinBits(byte* output, uint8_t input, uint16_t bitWidth, uint16_t
  // bitPosition) {
  //   uint16_t byteIndex = bitPosition >> 3;   // /8
  //   uint8_t  bitIndex  = bitPosition & 7;    // %8
  //   // Using a WORD to allow for a boundary crossing
  //   uint16_t aligned = (uint16_t)input << (8 - bitWidth);
  //   output[byteIndex] |= aligned >> bitIndex;
  //   if (bitIndex + bitWidth > 8) {  // spans across two bytes
  //     output[byteIndex + 1] |= aligned << (8 - bitIndex);
  //   }
  // }
  //
  // __attribute__((optimize("-Ofast")))
  // byte reverseBits(byte data) {
  //   data = (data & 0xF0) >> 4 | (data & 0x0F) << 4;
  //   data = (data & 0xCC) >> 2 | (data & 0x33) << 2;
  //   data = (data & 0xAA) >> 1 | (data & 0x55) << 1;
  //   return data;
  // }
  //
  // __attribute__((optimize("-Ofast")))
  // void swap(byte &a, byte &b) {
  //   byte temp = a;
  //   a = b;
  //   b = temp;
  // }

  
// void Utils::join6Bits(byte* output, uint8_t input, uint16_t bitPosition) {
//   uint16_t byteIndex = bitPosition >> 3;
//   uint8_t bitIndex = bitPosition & 7;
//   uint8_t maskedInput = input & 0x3F;

//   switch (bitIndex) {
//     case 0: 
//       output[byteIndex] |= (maskedInput << 2); 
//       break;
//     case 1: 
//       output[byteIndex] |= (maskedInput << 1); 
//       break;
//     case 2: 
//       output[byteIndex] |= maskedInput;        
//       break;
//     case 3: 
//       output[byteIndex]     |= (maskedInput >> 1); 
//       output[byteIndex + 1] |= (maskedInput << 7); 
//       break;
//     case 4: 
//       output[byteIndex]     |= (maskedInput >> 2); 
//       output[byteIndex + 1] |= (maskedInput << 6); 
//       break;
//     case 5: 
//       output[byteIndex]     |= (maskedInput >> 3); 
//       output[byteIndex + 1] |= (maskedInput << 5); 
//       break;
//     case 6: 
//       output[byteIndex]     |= (maskedInput >> 4); 
//       output[byteIndex + 1] |= (maskedInput << 4); 
//       break;
//     case 7: 
//       output[byteIndex]     |= (maskedInput >> 5); 
//       output[byteIndex + 1] |= (maskedInput << 3); 
//       break;
//   }
// }




// -----------------------------------------------------------------------------
// QOI -> ZX Spectrum colour screen support
// -----------------------------------------------------------------------------
// The Spectrum has one INK/PAPER pair per 8x8 cell, with one shared BRIGHT bit.
// This loader makes two streaming passes over the QOI file:
//   1. Pick the two most common Spectrum colours in each 8x8 cell and write
//      the 768 attribute bytes.
//   2. Re-decode the image and use a small 4x4 ordered dither between that
//      cell's INK and PAPER colours while writing the 1-bit bitmap.
// No full image is held in Nano SRAM.

/*
namespace {

class QoiStreamReader {
public:
  explicit QoiStreamReader(FatFile& file) : _file(file), _pos(0), _size(0) {}

  bool readByte(uint8_t& value) {
    if (_pos >= _size) {
      const int count = _file.read(_buffer, sizeof(_buffer));
      if (count <= 0) return false;
      _pos = 0;
      _size = (uint8_t)count; // at most sizeof(_buffer) == 32
    }
    value = _buffer[_pos++];
    return true;
  }

private:
  FatFile& _file;
  uint8_t _buffer[32];
  uint8_t _pos;
  uint8_t _size;
};

static uint8_t qoiHash(const QoiPixel& p) {
  const uint16_t hash = (uint16_t)p.r * 3u + (uint16_t)p.g * 5u +
                        (uint16_t)p.b * 7u + (uint16_t)p.a * 11u;
  return (uint8_t)(hash & 0x3Fu);
}

class QoiDecoder {
public:
  QoiDecoder(QoiStreamReader& reader, uint32_t pixelCount)
    : _reader(reader), _pixel{0, 0, 0, 255}, _remaining(pixelCount), _run(0) {
    memset(_index, 0, sizeof(_index));
  }

  bool next(QoiPixel& output) {
    if (_remaining == 0) return false;

    if (_run != 0) {
      --_run;
    } else {
      uint8_t b1;
      if (!_reader.readByte(b1)) return false;

      if (b1 == 0xFE) {                  // QOI_OP_RGB
        if (!_reader.readByte(_pixel.r) || !_reader.readByte(_pixel.g) ||
            !_reader.readByte(_pixel.b)) return false;
      } else if (b1 == 0xFF) {           // QOI_OP_RGBA
        if (!_reader.readByte(_pixel.r) || !_reader.readByte(_pixel.g) ||
            !_reader.readByte(_pixel.b) || !_reader.readByte(_pixel.a)) return false;
      } else {
        switch (b1 & 0xC0) {
          case 0x00:                    // QOI_OP_INDEX
            _pixel = _index[b1 & 0x3F];
            break;

          case 0x40: {                  // QOI_OP_DIFF
            const int8_t dr = (int8_t)((b1 >> 4) & 0x03) - 2;
            const int8_t dg = (int8_t)((b1 >> 2) & 0x03) - 2;
            const int8_t db = (int8_t)(b1 & 0x03) - 2;
            _pixel.r = (uint8_t)(_pixel.r + dr);
            _pixel.g = (uint8_t)(_pixel.g + dg);
            _pixel.b = (uint8_t)(_pixel.b + db);
            break;
          }

          case 0x80: {                  // QOI_OP_LUMA
            uint8_t b2;
            if (!_reader.readByte(b2)) return false;
            const int8_t dg = (int8_t)(b1 & 0x3F) - 32;
            const int8_t dr_dg = (int8_t)(b2 >> 4) - 8;
            const int8_t db_dg = (int8_t)(b2 & 0x0F) - 8;
            _pixel.r = (uint8_t)(_pixel.r + dg + dr_dg);
            _pixel.g = (uint8_t)(_pixel.g + dg);
            _pixel.b = (uint8_t)(_pixel.b + dg + db_dg);
            break;
          }

          default:                       // QOI_OP_RUN
            _run = b1 & 0x3F;            // this pixel plus _run repeats
            if (_run > (_remaining - 1UL)) return false;
            break;
        }
      }

      _index[qoiHash(_pixel)] = _pixel;
    }

    output = _pixel;
    --_remaining;
    return true;
  }

  bool finished() const { return _remaining == 0; }

private:
  QoiStreamReader& _reader;
  QoiPixel _index[64];
  QoiPixel _pixel;
  uint32_t _remaining;
  uint8_t _run;
};

// Palette order follows the Spectrum attribute bits: black, blue, red,
// magenta, green, cyan, yellow, white. Entries 8-15 are BRIGHT.
static const uint8_t QOI_ZX_PALETTE[16][3] PROGMEM = {
  {  0,   0,   0}, {  0,   0, 205}, {205,   0,   0}, {205,   0, 205},
  {  0, 205,   0}, {  0, 205, 205}, {205, 205,   0}, {205, 205, 205},
  {  0,   0,   0}, {  0,   0, 255}, {255,   0,   0}, {255,   0, 255},
  {  0, 255,   0}, {  0, 255, 255}, {255, 255,   0}, {255, 255, 255}
};

static const uint8_t QOI_BAYER4[16] PROGMEM = {
   0,  8,  2, 10,
  12,  4, 14,  6,
   3, 11,  1,  9,
  15,  7, 13,  5
};

static uint8_t qoiPaletteChannel(uint8_t colour, uint8_t channel) {
  return pgm_read_byte(&QOI_ZX_PALETTE[colour & 0x0F][channel]);
}

static uint8_t qoiComposite(uint8_t channel, uint8_t alpha) {
  return (uint8_t)(((uint16_t)channel * alpha + 127u) / 255u);
}

static uint8_t qoiNearestPalette(const QoiPixel& p) {
  const uint8_t r = qoiComposite(p.r, p.a);
  const uint8_t g = qoiComposite(p.g, p.a);
  const uint8_t b = qoiComposite(p.b, p.a);
  uint32_t bestDistance = 0xFFFFFFFFUL;
  uint8_t best = 0;

  for (uint8_t i = 0; i < 16; ++i) {
    // Use 32-bit signed intermediates: AVR int is only 16 bits, and
    // channel differences can be as large as 255 (255 * 255 overflows int16).
    const int32_t dr = (int16_t)r - qoiPaletteChannel(i, 0);
    const int32_t dg = (int16_t)g - qoiPaletteChannel(i, 1);
    const int32_t db = (int16_t)b - qoiPaletteChannel(i, 2);
    const uint32_t distance = (uint32_t)(dr * dr) +
                              (uint32_t)(dg * dg) * 2UL +
                              (uint32_t)(db * db);
    if (distance < bestDistance) {
      bestDistance = distance;
      best = i;
    }
  }
  return best;
}

static void qoiSetPacked4(uint8_t* row, uint16_t x, uint8_t value) {
  uint8_t& target = row[x >> 1];
  if ((x & 1u) == 0) target = (uint8_t)((target & 0x0F) | (value << 4));
  else               target = (uint8_t)((target & 0xF0) | (value & 0x0F));
}

static uint8_t qoiGetPacked4(const uint8_t* row, uint16_t x) {
  const uint8_t value = row[x >> 1];
  return (x & 1u) ? (value & 0x0F) : (value >> 4);
}

static bool qoiReadEndMarker(QoiStreamReader& reader) {
  for (uint8_t i = 0; i < QOI_END_MARKER_SIZE; ++i) {
    uint8_t value;
    if (!reader.readByte(value) || value != (i == 7 ? 0x01 : 0x00)) return false;
  }
  return true;
}

static uint16_t qoiAttributeRowAddress(uint8_t row) {
  // Spectrum attributes are a linear 24-row x 32-column table at 0x5800.
  return (uint16_t)(ZX_SCREEN_ATTR_ADDRESS_START + (uint16_t)row * 32u);
}

static void qoiSend32(uint16_t address, const uint8_t* data) {
  Copy32Packet packet{};
  packet.dest_addr_high = (uint8_t)(address >> 8);
  packet.dest_addr_low  = (uint8_t)address;
  Z80Bus::sendBytes8((uint8_t*)&packet, sizeof(packet));
  Z80Bus::sendBytes8((uint8_t*)data, 32);
}

// Pick the best same-BRIGHT pair for each 8x8 cell. We choose the two most
// frequent palette entries in each brightness group, then the group whose
// best pair covers the most pixels. PAPER is the more frequent colour.
static void qoiChooseAttributes(uint8_t counts[32][16], uint8_t attributes[32]) {
  for (uint8_t cell = 0; cell < 32; ++cell) {
    uint8_t bestScore = 0;
    uint8_t bestBright = 0;
    uint8_t bestPaper = 0;
    uint8_t bestInk = 0;

    for (uint8_t bright = 0; bright < 2; ++bright) {
      const uint8_t base = bright ? 8 : 0;
      uint8_t firstColour = base;
      uint8_t secondColour = base;
      uint8_t firstCount = 0;
      uint8_t secondCount = 0;

      for (uint8_t colour = base; colour < (uint8_t)(base + 8); ++colour) {
        const uint8_t count = counts[cell][colour];
        if (count > firstCount) {
          secondCount = firstCount;
          secondColour = firstColour;
          firstCount = count;
          firstColour = colour;
        } else if (count > secondCount) {
          secondCount = count;
          secondColour = colour;
        }
      }

      const uint8_t score = (uint8_t)(firstCount + secondCount);
      if (score > bestScore || bright == 0) {
        bestScore = score;
        bestBright = bright;
        bestPaper = firstColour;
        bestInk = (secondCount == 0) ? firstColour : secondColour;
      }
    }

    attributes[cell] = (uint8_t)((bestBright ? 0x40 : 0) |
                                  ((bestPaper & 7u) << 3) |
                                  (bestInk & 7u));
  }
}

// Pass 1: build one packed 4-bit palette-index scanline, collect a histogram
// for each 8x8 cell, then write its Spectrum attribute row when 8 output rows
// have been accumulated. This also handles source images shorter than 192px.
static bool qoiBuildAttributes(FatFile& file, uint32_t width, uint32_t height,
                               uint32_t pixelCount) {
  QoiStreamReader reader(file);
  QoiDecoder decoder(reader, pixelCount);
  uint8_t paletteRow[128];
  uint8_t counts[32][16];
  memset(counts, 0, sizeof(counts));

  uint16_t destY = 0;
  uint8_t attributeRow = 0;
  for (uint32_t srcY = 0; srcY < height; ++srcY) {
    memset(paletteRow, 0, sizeof(paletteRow));
    uint16_t destX = 0;

    for (uint32_t srcX = 0; srcX < width; ++srcX) {
      QoiPixel pixel;
      if (!decoder.next(pixel)) return false;
      const uint8_t colour = qoiNearestPalette(pixel);

      while (destX < 256 && (((uint32_t)destX * width) >> 8) == srcX) {
        qoiSetPacked4(paletteRow, destX, colour);
        ++destX;
      }
    }
    if (destX != 256) return false;

    while (destY < 192 && (((uint32_t)destY * height) / 192UL) == srcY) {
      for (uint16_t x = 0; x < 256; ++x) {
        ++counts[x >> 3][qoiGetPacked4(paletteRow, x)];
      }
      ++destY;

      if ((destY & 7u) == 0) {
        uint8_t attributes[32];
        qoiChooseAttributes(counts, attributes);
        qoiSend32(qoiAttributeRowAddress(attributeRow), attributes);
        ++attributeRow;
        memset(counts, 0, sizeof(counts));
      }
    }
  }

  return destY == 192 && attributeRow == 24 &&
         decoder.finished() && qoiReadEndMarker(reader);
}

static uint32_t qoiPaletteDistance(uint8_t first, uint8_t second) {
  // Keep products 32-bit on AVR (ATmega328P has 16-bit int).
  const int32_t dr = (int16_t)qoiPaletteChannel(first, 0) - qoiPaletteChannel(second, 0);
  const int32_t dg = (int16_t)qoiPaletteChannel(first, 1) - qoiPaletteChannel(second, 1);
  const int32_t db = (int16_t)qoiPaletteChannel(first, 2) - qoiPaletteChannel(second, 2);
  return (uint32_t)(dr * dr) + (uint32_t)(dg * dg) * 2UL +
         (uint32_t)(db * db);
}

static bool qoiDitherPaletteToInk(uint8_t sample, uint8_t ink, uint8_t paper,
                                  uint8_t x, uint8_t y) {
  if (ink == paper) return false;

  const uint32_t dInk = qoiPaletteDistance(sample, ink);
  const uint32_t dPaper = qoiPaletteDistance(sample, paper);
  const uint32_t total = dInk + dPaper;
  if (total == 0) return false;

  const uint8_t matrix = pgm_read_byte(&QOI_BAYER4[((y & 3u) << 2) | (x & 3u)]);
  const uint8_t threshold = (uint8_t)(matrix * 2u + 1u); // 1..31
  return (dPaper * 32UL) > (total * threshold);
}

// Pass 2: decode again, now using the stored attributes to dither between
// each cell's INK and PAPER colours and write the normal ZX bitmap scanlines.
static bool qoiDrawBitmap(FatFile& file, uint32_t width, uint32_t height,
                          uint32_t pixelCount) {
  QoiStreamReader reader(file);
  QoiDecoder decoder(reader, pixelCount);
  // 4-bit palette indices: 128 bytes instead of a 768-byte RGB scanline.
  uint8_t paletteRow[128];
  uint8_t attributes[32];
  uint8_t bitmapRow[32];
  uint16_t destY = 0;

  for (uint32_t srcY = 0; srcY < height; ++srcY) {
    memset(paletteRow, 0, sizeof(paletteRow));
    uint16_t destX = 0;
    for (uint32_t srcX = 0; srcX < width; ++srcX) {
      QoiPixel pixel;
      if (!decoder.next(pixel)) return false;
      const uint8_t colour = qoiNearestPalette(pixel);

      while (destX < 256 && (((uint32_t)destX * width) >> 8) == srcX) {
        qoiSetPacked4(paletteRow, destX, colour);
        ++destX;
      }
    }
    if (destX != 256) return false;

    while (destY < 192 && (((uint32_t)destY * height) / 192UL) == srcY) {
      if ((destY & 7u) == 0) {
        const uint16_t attrAddress = qoiAttributeRowAddress((uint8_t)(destY >> 3));
        Z80Bus::beginBulkRead(attrAddress, 32);
        for (uint8_t i = 0; i < 32; ++i) attributes[i] = Z80Bus::bulkReadByte();
        Z80Bus::endBulkRead();
      }

      memset(bitmapRow, 0, sizeof(bitmapRow));
      for (uint16_t x = 0; x < 256; ++x) {
        const uint8_t attr = attributes[x >> 3];
        const uint8_t brightBase = (attr & 0x40u) ? 8 : 0;
        const uint8_t paper = (uint8_t)(brightBase | ((attr >> 3) & 7u));
        const uint8_t ink = (uint8_t)(brightBase | (attr & 7u));
        const uint8_t sample = qoiGetPacked4(paletteRow, x);

        if (qoiDitherPaletteToInk(sample, ink, paper,
                                  (uint8_t)x, (uint8_t)destY)) {
          bitmapRow[x >> 3] |= (uint8_t)(0x80u >> (x & 7u));
        }
      }

      const uint16_t bitmapAddress = Utils::zx_spectrum_screen_address((uint8_t)destY);
      qoiSend32(bitmapAddress, bitmapRow);
      ++destY;
    }
  }

  return destY == 192 && decoder.finished() && qoiReadEndMarker(reader);
}

} // namespace

// QOI loader: stretches any valid non-zero image to 256x192. The Spectrum
// attribute RAM receives one best-fit INK/PAPER pair per 8x8 character cell.
bool Utils::loadQoiToScreen(FatFile& file) {
  uint8_t header[QOI_HEADER_SIZE];
  if (file.read(header, sizeof(header)) != (int)sizeof(header) ||
      header[0] != 'q' || header[1] != 'o' ||
      header[2] != 'i' || header[3] != 'f') {
    file.close();
    return false;
  }

  const uint32_t width = ((uint32_t)header[4] << 24) |
                         ((uint32_t)header[5] << 16) |
                         ((uint32_t)header[6] << 8)  | header[7];
  const uint32_t height = ((uint32_t)header[8] << 24) |
                          ((uint32_t)header[9] << 16) |
                          ((uint32_t)header[10] << 8) | header[11];
  const uint8_t channels = header[12];
  const uint8_t colourSpace = header[13];

  if (width == 0 || height == 0 || width > 65535UL || height > 65535UL ||
      (channels != 3 && channels != 4) || colourSpace > 1) {
    file.close();
    return false;
  }

  const uint32_t pixelCount = width * height;
  bool ok = true;

  // The attribute pass replaces all 768 attribute bytes. Keep the familiar
  // BMP-loader fallback colour visible while the first pass is running.
  Z80Bus::sendFillCommand(ZX_SCREEN_ATTR_ADDRESS_START,
                          ZX_SCREEN_ATTR_SIZE, COL::WHITE_BLACK);

  if (!qoiBuildAttributes(file, width, height, pixelCount)) {
    ok = false;
  } else if (!file.seekSet(QOI_HEADER_SIZE)) {
    ok = false;
  } else if (!qoiDrawBitmap(file, width, height, pixelCount)) {
    ok = false;
  }

  file.close();
  return ok;
}


*/