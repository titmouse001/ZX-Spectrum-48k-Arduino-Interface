#include "SnapSNA.h"

#include "BufferManager.h"
#include "Snapshot.h"
#include "Utils.h"
#include "Z80Bus.h"

// -----------------------------------------------------------------------------------------------
// .SNA FILE
//   48K : 27 byte header + 48K RAM (PC is on the stack)
//   128K: 48K image + PC, last 7FFD write, TR-DOS flag + the remaining 16K
//   banks in ascending order
// -----------------------------------------------------------------------------------------------

namespace {  // anonymous supporting namespace

using Snapshot::TEMP_STACK_SIZE;
constexpr bool ENABLE_LOADING_EFFECTS = true;

// Banks 5, 2 and the currently paged bank, from the 48K portion of the file.
// The header + first TEMP_STACK_SIZE bytes must already have been loaded.
bool transfer48KImage(FatFile* pFile) {
  return Z80Bus::transferSnaData(
      pFile, ZX_SCREEN_ADDRESS_START + TEMP_STACK_SIZE,
      ZX_SPECTRUM_48K_TOTAL_MEMORY - TEMP_STACK_SIZE, ENABLE_LOADING_EFFECTS);
}

// Validate the 128K trailer before any RAM is modified.
// failure sets 'reason' (may stay null).
bool readTrailer128K(FatFile* pFile, uint32_t fileSize, Z80Registers* regs,
                     uint8_t& pagingValue, const __FlashStringHelper*& reason) {
  uint8_t trailer[4];
  if (!pFile->seekSet(SNA_128K_RAM_OFFSET) ||
      pFile->read(trailer, sizeof(trailer)) != sizeof(trailer)) {
    return false;
  }

  pagingValue = trailer[2];
  const uint8_t currentBank = pagingValue & 0x07;
  const uint8_t remainingBanks = (currentBank == 2 || currentBank == 5) ? 6 : 5;
  const uint32_t expectedSize = SNAPSHOT_FILE_SIZE_48K + 4UL +
                                (uint32_t)remainingBanks * SNA_128K_BANK_SIZE;

  if (fileSize != expectedSize) return false;

  if (trailer[3] != 0) {  // TR-DOS ROM paged
    reason = F("TR-DOS ROM not supported");
    return false;
  }
  if (!Z80Bus::has128KBanking()) {
    reason = F("Requires 128K Spectrum");
    return false;
  }

  regs->Z80Snapshot = true;  // 128K SNA stores PC explicitly in its trailer
  regs->pc_lo = trailer[0];
  regs->pc_hi = trailer[1];
  return true;
}

// Transfer every RAM bank of a (validated) 128K SNA, then restore the exact
// paging state. The caller is responsible for resetting paging if this fails
// part way through.
bool transfer128K(FatFile* pFile, uint8_t pagingValue) {
  const uint8_t currentBank = pagingValue & 0x07;

  // Select the snapshot's currently paged bank. The final write restores the
  // snapshot's shadow-screen and ROM selection bits.
  const uint8_t workingPagingValue = (pagingValue & 0x10) | currentBank;
  Z80Bus::pageRam7FFD(workingPagingValue);

  if (!pFile->seekSet(sizeof(SNAHeader) + TEMP_STACK_SIZE) ||
      !transfer48KImage(pFile)) {
    return false;
  }

  // The five (or six, when bank 2/5 is duplicated in the front section)
  // remaining 16K pages are stored in ascending bank-number order.
  if (!pFile->seekSet(SNA_128K_BANKS_OFFSET)) return false;

  for (uint8_t bank = 0; bank < 8; ++bank) {
    if (bank == 2 || bank == 5 || bank == currentBank) continue;

    Z80Bus::pageRam7FFD((workingPagingValue & 0x10) | bank);
    if (!Z80Bus::transferSnaData(pFile, 0xC000, SNA_128K_BANK_SIZE, ENABLE_LOADING_EFFECTS)) {
      return false;
    }
  }

  // Last thing - Restore the exact paging state from the SNA.
  Z80Bus::pageRam7FFD(pagingValue);
  return true;
}

}  // namespace

namespace SnapSNA {

void load(FatFile* pFile) {
  const uint32_t fileSize = pFile->fileSize();
  const bool is48K = fileSize == SNAPSHOT_FILE_SIZE_48K;
  const bool is128K = fileSize == SNAPSHOT_FILE_SIZE_128K ||
                      fileSize == SNAPSHOT_FILE_SIZE_128K_DUP;

  if (!is48K && !is128K) {
    Snapshot::showLoadError(pFile);
    return;
  }

  const uint16_t mark = BufferManager::getMark();
  Z80Registers* regs = (Z80Registers*)BufferManager::allocate(sizeof(Z80Registers));

  // These first three bytes are used as the launcher's temporary stack and
  // restored immediately after the game starts.
  uint8_t damagedScreenBytes[TEMP_STACK_SIZE];

  if (!regs || !pFile->seekSet(0) ||
      pFile->read((void*)&regs->header, sizeof(SNAHeader)) != sizeof(SNAHeader) ||
      pFile->read(damagedScreenBytes, TEMP_STACK_SIZE) != TEMP_STACK_SIZE) {
    BufferManager::freeToMark(mark);
    Snapshot::showLoadError(pFile);
    return;
  }

  // Put the Z80 stack in fixed bank 5. Besides protecting the screen bytes,
  // this keeps the stack valid while the $C000 window is paged to other banks.
  Snapshot::setTempStack();

  const __FlashStringHelper* reason = nullptr;
  bool pagingTouched = false;
  bool ok;

  if (is48K) {
    // Standard 48K-compatible map (banks 5, 2 and 0). 7FFD bit 5 is NOT set:
    // the launcher must remain able to load another 128K SNA later.
    Z80Bus::pageRam7FFD(0x00);
    regs->Z80Snapshot = false;  // 48K SNA stores PC on the stack
    ok = transfer48KImage(pFile);
  } else {
    uint8_t pagingValue = 0;
    ok = readTrailer128K(pFile, fileSize, regs, pagingValue, reason);
    if (ok) {
      pagingTouched = true;
      ok = transfer128K(pFile, pagingValue);
    }
  }

  if (!ok) {
    if (pagingTouched) Z80Bus::pageRam7FFD(0x00);
    Snapshot::abortLoad(pFile, damagedScreenBytes, mark, reason);
    return;
  }

  Snapshot::launch(regs, damagedScreenBytes, mark);
}

}  // namespace SnapSNA
