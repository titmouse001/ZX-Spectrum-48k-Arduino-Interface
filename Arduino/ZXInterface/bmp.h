#ifndef BMP_H
#define BMP_H

#include <stdint.h>

#pragma pack(push, 1)
struct BmpFileHeader {
    uint16_t bfType;      // 'BM'
    uint32_t bfSize;
    uint16_t bfReserved1;
    uint16_t bfReserved2;
    uint32_t bfOffBits;   // hdr[10]
}; // 14 bytes

struct BmpInfoHeader {
    uint32_t biSize;
    int32_t  biWidth;
    int32_t  biHeight;    // hdr[22]
    uint16_t biPlanes;
    uint16_t biBitCount;
    uint32_t biCompression;
    uint32_t biSizeImage;
    int32_t  biXPelsPerMeter;
    int32_t  biYPelsPerMeter;
    uint32_t biClrUsed;
    uint32_t biClrImportant;
}; // 40 bytes

struct BmpHeader {
    BmpFileHeader file;
    BmpInfoHeader info;
}; // 54 bytes
#pragma pack(pop)

static_assert(sizeof(BmpHeader) == 54, "BMP header layout wrong");
static_assert(offsetof(BmpHeader, file.bfOffBits) == 10, "");
static_assert(offsetof(BmpHeader, info.biHeight)  == 22, "");

#endif