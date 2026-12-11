#ifndef AY_SNA_H
#define AY_SNA_H

#include <stdint.h>

class FatFile;
struct Z80Registers;

namespace AySna {
uint16_t peekSongCount(FatFile* ay);
uint16_t peekDefaultSong(FatFile* ay);
bool streamToSpectrum(FatFile* ay, Z80Registers* regs, int16_t songNumber = -1);
uint16_t getSongCount();
uint8_t getSongName(FatFile* ay, char* out, uint8_t outSize);
void stop();
}

#endif
