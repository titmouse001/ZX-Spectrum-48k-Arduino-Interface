#ifndef PINS_H
#define PINS_H

#include <stdint.h>
#include <Pins_Arduino.h>

/* ====================================================
 * Pin Assignments: Arduino Nano to Z80 + Peripherals
 * ====================================================
 * ALL Z80 connections are via the ZX Spectrum 48K expansion port
 * (2 x 28-way edge connector: side A = component, side B = solder).
 * The Nano does not wire directly to the Z80 chip.
 *
 * !!! CRITICAL !!! D0/D1 (logical 0/1) carry the Z80 data bus.
 * Calling Serial.begin() drives D1 idle-HIGH and corrupts the bus.
 * Serial debugging is NOT available in this project.
 *
 * TWO NUMBERING SYSTEMS — do not confuse:
 *   LOGICAL  (0-based, used by the code): D0=0, D1=1 ... A0=14 ... A7=21
 *   PHYSICAL (1-based, DIP-30 header):    Pin 1 = TX1 = D1, Pin 2 = RX0 = D0
 *   NOTE THE SWAP: logical D0 is physical pin 2, NOT physical pin 1.
 *
 * NANO (logical) | PHYS |  Z80 + Support IC's (Spectrum exp. / internal)
 * ---------------+------+--------------------------------------------------
 * pin 0-7  D0-D7 | 2,1,5..10 | <-> Z80:D0-D7  [!] Serial disabled in code
 * pin 8/D8       | 11   | <-- Z80:/HALT   (Spectrum exp. B11, Z80 pin 18)
 * pin 9/D9       | 12   | <-- IC:74HC165 QH  (IC pin 9, serial data out)
 * pin 10/D10     | 13   | --> IC:74HC165 SH//LD (IC pin 1)
 * pin 11/D11     | 14   | --> SPI:SD MOSI
 * pin 12/D12     | 15   | <-- SPI:SD MISO
 * pin 13/D13     | 16   | --> SPI:SD SCK (+ onboard LED)
 * pin 14/A0      | 19   | --> Z80:/NMI    (Spectrum exp. B7, Z80 pin 17)
 * pin 15/A1      | 20   | --> ROM:pin 27 (ROM bank select, internal wire)
 * pin 16/A2      | 21   | <-> IC:74HC165 CLK (IC pin 2)  *** DOUBLE DUTY ***
 *                |      |     OUT: shift-register clock
 *                |      |     IN : temporarily grab as INPUT to monitor
 *                |      |          Z80 /IORQ line (valid I/O port address)
 * pin 17/A3      | 22   | --> Z80:/BUSRQ  (Spectrum exp. B8, Z80 pin 25)
 *                |      |     (was /RESET in an earlier rev; reset now external)
 * pin 18/A4      | 23   | --> SD-CARD CS  (74LVC125 level shifter, pin 5)
 * pin 19/A5      | 24   | --> /OE latch for 74HC574 (Z80 'OUT' capture)
 * pin 20/A6      | 25   |  -  Unused (analog-only, no PORT bit)
 * pin 21/A7      | 26   |  -  Unused (analog-only; was resistor-ladder buttons)
 */

namespace Pin {
  
//------------------------------------------------------------
// Z80 data bus D0–D7 (Arduino digital pins 0–7)

// LOGICAL   PHYS   PORT    SPECTRUM
//   0        2     PD0/RX   A19  Z80 D0  (not phys pin 1!)
//   1        1     PD1/TX   A20  Z80 D1  (physical header pin 1)
//   2..7    5..10  PD2..7   A21..A26
constexpr uint8_t Z80_D0Pin = 0;  // Arduino to z80 data (pin0,RX)
constexpr uint8_t Z80_D1Pin = 1;  // Arduino to z80 data (pin1,TX)
constexpr uint8_t Z80_D2Pin = 2;  // Arduino to z80 data (pin2)
constexpr uint8_t Z80_D3Pin = 3;  // Arduino to z80 data (pin3)
constexpr uint8_t Z80_D4Pin = 4;  // Arduino to z80 data (pin4)
constexpr uint8_t Z80_D5Pin = 5;  // Arduino to z80 data (pin5)
constexpr uint8_t Z80_D6Pin = 6;  // Arduino to z80 data (pin6)
constexpr uint8_t Z80_D7Pin = 7;  // Arduino to z80 data (pin7)

// Z80 control/status signals
constexpr uint8_t Z80_HALT = 8;   // Arduino pin8, PINB0 (PORT B) <- Z80 /HALT (Spectrum B11, Z80 pin 18)
constexpr uint8_t Z80_NMI = A0;   // pin14, PIN_A0 -> Z80 /NMI (Spectrum B7, Z80 pin 17, edge-triggered)
constexpr uint8_t ROM_HALF = A1;  // pin15, PIN_A1 -> ROM pin27 high/low bank select (sna or modified stock rom; internal, not via exp. port)
//constexpr uint8_t Z80_REST = A3; // 17;  // PIN_A3 to the Z80 Reset line (RESET REMOVED - NOW FREE)
constexpr uint8_t Z80_BUSREQ = A3; // pin17, PIN_A3 -> Z80 /BUSRQ (Spectrum B8, Z80 pin 25, active low)
constexpr uint8_t SD_CARD_CS = A4; // pin18, PIN_A4 -> SD /CS via 74LVC125 (IC pin 5)
constexpr uint8_t OE_LATCH = A5;   // pin19, PIN_A5 -> 74HC574 /OE (OUT-capture latch)

constexpr uint8_t ledPin = 13;  // onboard LED shares SPI:SD SCK

// ----------------------------------------------------------------------------------------------------
// 74HC165 shift-register (parallel-in to serial-out)
// Used to read 8 digital inputs (joystick) using only 3 Arduino pins
// ----------------------------------------------------------------------------------------------------
// Arduino connections to 74HC165:
//
// - PB1 (Arduino pin 9)  <- QH (pin 9 on 74HC165): Serial data output (read input bits here)
//
// - PB2 (Arduino pin 10) -> SH/LD (pin 1 on 74HC165): Shift/Load control (LOW to load inputs, HIGH to shift)
//
// - PC2 (Arduino pin A2) -> CLK (pin 2 on 74HC165): Clock input (shifts out next bit on rising edge)
//                           *** DOUBLE DUTY ***
//                           OUT: 74HC165 CLK (shift-register clock)
//                           IN : temporarily grab this pin as an INPUT (via a 1K resistor) to
//                                monitor the Z80's /IORQ line. When the Z80's A0–A7 hold a valid
//                                I/O port address for a read or write, this is a safe NMI entry
//                                point for breaking into a running game - most games should not
//                                be abusing the stack at that point!
//                           The firmware owns the pinMode(A2, ...) switching.
//
constexpr uint8_t ShiftRegDataPin  = 9;    // PB1: Serial data in from 74HC165 QH (IC pin 9)
constexpr uint8_t ShiftRegClockPin = A2;   // PC2: 74HC165 CLK OUT / Z80 /IORQ monitor IN (see Double Duty above)
constexpr uint8_t ShiftRegLatchPin = 10;   // PB2: Latch control to 74HC165 SH/LD
// ----------------------------------------------------------------------------------------------------
//
// (note: For ref lookup into analog input - see Arduino supporing "pins_arduino.h" pulled in by "Arduino.h")

}

#endif  // PINS_H