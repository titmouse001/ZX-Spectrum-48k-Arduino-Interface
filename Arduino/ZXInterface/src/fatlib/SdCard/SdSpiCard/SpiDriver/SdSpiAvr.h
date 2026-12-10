/**
 * Copyright (c) 2011-2025 Bill Greiman
 * This file is part of the SdFat library for SD memory cards.
 *
 * MIT License
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */


// ZXInterface SPI direct-register footprint savings made here!


// Use of in-line for AVR to save flash.
#define nop asm volatile("nop\n\t")
//------------------------------------------------------------------------------
inline void SdSpiArduinoDriver::activate() {
  SPCR = m_spcr;
  SPSR = m_spsr;
}
//------------------------------------------------------------------------------
// Pick the fastest SPI clock divider (/2../128) that does not exceed maxSck.
// Same result as SPISettings, but without the 32-bit divide.
inline void SdSpiArduinoDriver::setSckSpeed(uint32_t maxSck) {
  uint8_t n = 6;  // /128
  if (maxSck >= F_CPU / 2UL) n = 0;
  else if (maxSck >= F_CPU / 4UL) n = 1;
  else if (maxSck >= F_CPU / 8UL) n = 2;
  else if (maxSck >= F_CPU / 16UL) n = 3;
  else if (maxSck >= F_CPU / 32UL) n = 4;
  else if (maxSck >= F_CPU / 64UL) n = 5;
  // n: 0=/2 1=/4 2=/8 3=/16 4=/32 5=/64 6=/128
  m_spcr = _BV(SPE) | _BV(MSTR) | (n >> 1);       // SPR1:0, SPI mode 0, MSB first
  m_spsr = (n < 6 && !(n & 1)) ? _BV(SPI2X) : 0;  // double speed for /2 /8 /32
}
//------------------------------------------------------------------------------
inline void SdSpiArduinoDriver::begin(SdSpiConfig spiConfig) {
  (void)spiConfig;
  // As SPIClass::begin(): SS (D10/PB2) must stay an OUTPUT or the AVR drops to slave mode.
  if (!(DDRB & _BV(PB2))) PORTB |= _BV(PB2);
  DDRB |= _BV(PB2);
  SPCR |= _BV(MSTR);
  SPCR |= _BV(SPE);
  DDRB |= _BV(PB5) | _BV(PB3);  // SCK, MOSI (MISO overrides to input)
  // NOTE: SdSpiCard::begin() calls setSckSpeed() BEFORE this, so m_spcr/m_spsr are already set.
}
//------------------------------------------------------------------------------
inline void SdSpiArduinoDriver::deactivate() {}
//------------------------------------------------------------------------------
inline void SdSpiArduinoDriver::end() { SPCR &= ~_BV(SPE); }
//------------------------------------------------------------------------------
inline uint8_t SdSpiArduinoDriver::receive() {
  SPDR = 0XFF;
  while (!(SPSR & _BV(SPIF))) {
  }
  return SPDR;
}
//------------------------------------------------------------------------------
inline uint8_t SdSpiArduinoDriver::receive(uint8_t* buf, size_t count) {
  if (count == 0) {
    return 0;
  }
#ifdef SPSR
  SPDR = 0XFF;
  while (--count) {
    // nops optimize loop for 16MHz CPU 8 MHz SPI
    nop;
    nop;
    while (!(SPSR & _BV(SPIF))) {
    }
    uint8_t in = SPDR;
    SPDR = 0XFF;
    *buf++ = in;
  }
  while (!(SPSR & _BV(SPIF))) {
  }
  *buf = SPDR;
#elif defined(SPI_RXCIF_bm)
  SPI0.DATA = 0XFF;
  while (--count) {
    // nops optimize loop for ATmega4809 16MHz CPU 8 MHz SPI
    nop;
    nop;
    nop;
    nop;
    while (!(SPI0.INTFLAGS & SPI_RXCIF_bm)) {
    }
    uint8_t in = SPI0.DATA;
    SPI0.DATA = 0XFF;
    *buf++ = in;
  }
  while (!(SPI0.INTFLAGS & SPI_RXCIF_bm)) {
  }
  *buf = SPI0.DATA;
#else  // SPSR
#error Unsupported AVR CPU - edit SdFatConfig.h to use standard SPI library.
#endif  // SPSR
  return 0;
}
//------------------------------------------------------------------------------
inline void SdSpiArduinoDriver::send(uint8_t data) {
  SPDR = data;
  while (!(SPSR & _BV(SPIF))) {
  }
}
//------------------------------------------------------------------------------
inline void SdSpiArduinoDriver::send(const uint8_t* buf, size_t count) {
  if (count == 0) {
    return;
  }
#ifdef SPSR
  SPDR = *buf++;
  while (--count) {
    uint8_t b = *buf++;
    // nops optimize loop for 16MHz CPU 8 MHz SPI
    nop;
    nop;
    while (!(SPSR & (1 << SPIF))) {
    }
    SPDR = b;
  }
  while (!(SPSR & (1 << SPIF))) {
  }
#elif defined(SPI_RXCIF_bm)
  SPI0.DATA = *buf++;
  while (--count) {
    uint8_t b = *buf++;
    // nops optimize loop for ATmega4809 16MHz CPU 8 MHz SPI
    nop;
    nop;
    nop;
    while (!(SPI0.INTFLAGS & SPI_RXCIF_bm)) {
    }
    SPI0.DATA = b;
  }
  while (!(SPI0.INTFLAGS & SPI_RXCIF_bm)) {
  }
#else  // SPSR
#error Unsupported AVR CPU - edit SdFatConfig.h to use standard SPI library.
#endif  // SPSR
}
