#ifndef SNAPSHOT_H
#define SNAPSHOT_H

#include <Arduino.h>
#include <stdint.h>

struct Z80Registers;
class FatFile;

namespace Snapshot {  // Shared helpers 

// The launcher parks the Z80 stack at the start of screen memory while loading.
// These first bytes get corrupted and are patched back once the game is running.
constexpr uint8_t TEMP_STACK_SIZE = 3;

// Point the Z80 stack at screen RAM (call before sending any snapshot data).
void setTempStack();

// Full-screen "Load Error: <filename>" with an optional reason line.
void showLoadError(FatFile* pFile, const __FlashStringHelper* reason = nullptr);

// Clean up with error
void abortLoad(FatFile* pFile, const uint8_t* damagedScreenBytes, uint16_t allocMark,
               const __FlashStringHelper* reason = nullptr);

// Start game
void launch(FatFile* pFile, Z80Registers* regs, const uint8_t* damagedScreenBytes, uint16_t allocMark);

}  // namespace Snapshot

#endif
