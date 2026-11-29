#ifndef BUFFER_MANAGER_H
#define BUFFER_MANAGER_H

#include <stdint.h>

constexpr uint16_t POOL_SIZE = (512);  
  
namespace BufferManager {
  extern uint8_t pool[POOL_SIZE];
  extern uint16_t poolOffset;

//#define  _DEBUG_POOL_SIZE_ENABLED_ 1

#ifdef _DEBUG_POOL_SIZE_ENABLED_
  extern uint16_t poolOffsetLastMax;  // BEBUG ONLY
#endif

  uint8_t* allocate(uint16_t size);  // Nano only has 2KB
  uint16_t getMark();
  void freeToMark(uint16_t mark);
  void resetPool();
}

#endif

