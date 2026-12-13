#include <stdint.h>
#include "Draw.h"
#include "Z80Bus.h"
#include "utils.h"
#include "RenderFont.h"
#include "constants.h"
#include "PacketTypes.h"
#include "BufferManager.h"

#include "FontData.h"

constexpr uint16_t RENDER_SIZE = (SmallFont::FNT_BUFFER_SIZE * SmallFont::FNT_HEIGHT);// + sizeof(Copy32Packet);
constexpr uint16_t PIX_INC = 0x0100;  // within same character -> +256 for next pixel line
constexpr uint16_t screen_width_offset = ZX_SCREEN_WIDTH_BYTES - (7 * PIX_INC);


/* textLine: 
 * Draws up to a full-width line of text (32 bytes per line). Text must be NULL-terminated and no longer
 * than 42 characters (font width is 6 pixels, screen width 256 pixels -> max 42 chars)
 *
 * NOTE: ypos must be a multiple of 8 (8 pixel Y-grid aligned)
 * This avoids worrying about text going over "Screen Third" screen sections.
 */
//  __attribute__((optimize("-Ofast"))) 
// void Draw::textLineOLD(uint8_t ypos, const char *message) {
//     uint16_t mark = BufferManager::getMark();
//     uint8_t *fontData = BufferManager::allocate(RENDER_SIZE);     // 32*7+4
//     RenderFont::prepareTextGraphics(fontData, message);
//     uint16_t destAddr = Utils::zx_spectrum_screen_address(0, ypos);
//     uint8_t addr_high = static_cast<uint8_t>(destAddr >> 8);
//     uint8_t addr_low  = static_cast<uint8_t>(destAddr & 0xFF);

//     Copy32Packet pkt;
//     pkt.dest_addr_low = addr_low;

//     for (uint8_t y = 0; y < SmallFont::FNT_HEIGHT; ++y) {
//         pkt.dest_addr_high = addr_high++;
//         Z80Bus::sendBytes8(reinterpret_cast<uint8_t*>(&pkt), sizeof(Copy32Packet));  // header
//         Z80Bus::sendBytes8(fontData, SmallFont::FNT_BUFFER_SIZE);                    // body
//         fontData += SmallFont::FNT_BUFFER_SIZE;
//     }
//     BufferManager::freeToMark(mark);
// }

/* textLine: 
 * Draws up to a full-width line of text (32 bytes per line). Text must be NULL-terminated and no longer
 * than 42 characters (font width is 6 pixels, screen width 256 pixels -> max 42 chars)
 */
//__attribute__((optimize("-Ofast"))) 
static uint16_t textRowAddress(uint8_t row) {
    constexpr uint8_t SCREEN_START_HI = ZX_SCREEN_ADDRESS_START >> 8;   // 0x40
    return ((uint16_t)(SCREEN_START_HI | (row & 0x18)) << 8) | (uint8_t)(row << 5);
}

void Draw::textLineAtRow(uint8_t row, const char *message) {
    const uint16_t destAddr = textRowAddress(row);

    // stays for now - using it as a clear on null (need a new z80 clear/fill with stride)

    uint16_t mark = BufferManager::getMark();
    uint8_t *fontData = BufferManager::allocate(RENDER_SIZE);     // 32*7
    RenderFont::prepareTextGraphics(fontData, message);
    Copy32x7WithFixedStride pkt(destAddr);
    Z80Bus::sendBytes8(reinterpret_cast<uint8_t*>(&pkt), sizeof(Copy32x7WithFixedStride));  // header
    Z80Bus::sendBytes(fontData, SmallFont::FNT_BUFFER_SIZE * 7);  // data 32x7 (+internal stride)
    BufferManager::freeToMark(mark);
}

//__attribute__((optimize("-Ofast"))) 
void Draw::textLine(const char *message, uint8_t *workingData, uint8_t row) {
    const uint16_t destAddr = textRowAddress(row);
    workingData[2] = (uint8_t)(destAddr >> 8);
    workingData[3] = (uint8_t)destAddr;
    RenderFont::prepareTextGraphics(&workingData[4], message);
    Z80Bus::sendBytes(workingData, 4 + (SmallFont::FNT_BUFFER_SIZE * 7));  // 32x7 data + header
}

void Draw::textCore(uint8_t xpos, uint8_t ypos, const void *str, bool isFlash) {
    uint16_t mark = BufferManager::getMark();
    uint8_t *buffer = BufferManager::allocate(RENDER_SIZE);
    uint8_t charCount;
    
    if (isFlash) {
        charCount = RenderFont::prepareTextGraphics_P(buffer, reinterpret_cast<const __FlashStringHelper*>(str));
    } else {
        charCount = RenderFont::prepareTextGraphics(buffer, reinterpret_cast<const char*>(str));
    }
    
    drawTextInternal(xpos, ypos, charCount, buffer);
    BufferManager::freeToMark(mark);
}

void Draw::drawTextInternal(uint8_t xpos, uint8_t ypos, uint8_t charCount, uint8_t *fontData) {

    CopyPacket pkt;
    const uint8_t byteWidth = ((charCount * (SmallFont::FNT_WIDTH + SmallFont::FNT_GAP)) + 7) / 8;
    pkt.amount = byteWidth;

    for (uint8_t y = 0; y < SmallFont::FNT_HEIGHT; y++, fontData += SmallFont::FNT_BUFFER_SIZE) {
        const uint16_t destAddr = Utils::zx_spectrum_screen_address(xpos, ypos + y);
        pkt.dest_addr_high = static_cast<uint8_t>(destAddr >> 8);
        pkt.dest_addr_low  = static_cast<uint8_t>(destAddr & 0xFF);
        Z80Bus::sendBytes8(reinterpret_cast<uint8_t*>(&pkt), sizeof(CopyPacket));
        Z80Bus::sendBytes8(fontData, byteWidth);
    }
}

