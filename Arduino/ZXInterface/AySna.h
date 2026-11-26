#ifndef AY_SNA_H
#define AY_SNA_H

#include <stdint.h>

class FatFile;
struct Z80Registers;

namespace AySna {
bool streamToSpectrum(FatFile* ay, Z80Registers* regs,
                      uint8_t damagedScreenBytes[3]);
}

#endif
