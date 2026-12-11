#ifndef SNAPSHOT_SAVE_H
#define SNAPSHOT_SAVE_H

class FatFile;
struct Z80Registers;

namespace SnapshotSave {

using ProgressCallback = void (*)(void* context);

// Save the current machine state as a standard 48K or 128K snapshot.
// 128K capture assumes the interface's normal unlocked 7FFD value (0x00):
// bank 0 is paged at $C000, screen bank 5 is visible, and ROM 0 is selected.
// Games that change 7FFD paging while running are not captured faithfully.
bool saveSNA(FatFile& file, Z80Registers* regs,
             ProgressCallback progress = nullptr, void* context = nullptr);
bool saveZ80(FatFile& file, Z80Registers* regs,
             ProgressCallback progress = nullptr, void* context = nullptr);

}  // namespace SnapshotSave

#endif
