#ifndef PSG_PLAYER_H
#define PSG_PLAYER_H

#include <stdint.h>
#include "SdCardSupport.h"

// Streams a .PSG file to Z80-side AY player
class PsgPlayer {
public:

  static void play(FatFile* pFile);
};

#endif
