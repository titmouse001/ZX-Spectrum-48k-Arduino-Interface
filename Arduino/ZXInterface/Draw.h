#ifndef DRAW_H
#define DRAW_H

#include <stdint.h>
#include "WString.h" // __FlashStringHelper

namespace Draw {

    void textCore(uint8_t xpos, uint8_t ypos, const void *str, bool isFlash);
        inline void text_P(uint8_t xpos, uint8_t ypos, const __FlashStringHelper *flashStr) {
        textCore(xpos, ypos, flashStr, true);
    }
    inline void text(uint8_t xpos, uint8_t ypos, const char *message) {
        textCore(xpos, ypos, message, false);
    }
   
    void textLineAtRow(uint8_t row, const char *message);
    void textLine(const char *message,  uint8_t *workingData, uint8_t row);
    void drawTextInternal(uint8_t xpos, uint8_t ypos, uint8_t charCount, uint8_t *outputLine);
}


#endif