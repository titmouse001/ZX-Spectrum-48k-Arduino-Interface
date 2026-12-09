#ifndef Z80_SNAPSHOT_H
#define Z80_SNAPSHOT_H

#include <stdint.h>
#include "Constants.h"
//#include "src/fatlib/SdFat.h"
//#include "utils.h"
struct Z80Registers;
class FatFile;

//-----------------------------------------
// .Z80 FILE FORMAT - EXTENDED HEADERS ver2/3
//-----------------------------------------
constexpr uint8_t Z80_EXT_PC_LOW = 0;
constexpr uint8_t Z80_EXT_PC_HIGH = 1;
constexpr uint8_t Z80_EXT_HW_MODE = 2;
constexpr uint8_t Z80_EXT_7FFD_PORT = 3; // Last OUT to 0x7FFD (128K machine) or SamRam (48K)
constexpr uint8_t Z80_EXT_IF1_PAGE_STATUS = 4; // 0xFF if IF1 ROM is paged, 0x00 if not
constexpr uint8_t Z80_EXT_FLAGS3 = 5; // Bit 0: R bit 7 (different from V1); Bit 1: LDIR active; Bit 2: AY-3-8912 active (48K)
constexpr uint8_t Z80_EXT_FFFD_PORT = 6; // Last OUT to 0xFFFD
constexpr uint8_t Z80_EXT_AY_REGS_START = 7; // AY-3-8912 registers (16 bytes)

constexpr uint8_t Z80_V2_HEADERLENGTH = 23; // Length of the extended header for V2
constexpr uint8_t Z80_V3_HEADERLENGTH = 54; // Length of the extended header for V3
constexpr uint8_t Z80_V3X_HEADERLENGTH = 55; //


//-----------------------------------------
// Z80 FILE FORMAT
//-----------------------------------------

enum BlockReadResult : uint8_t {
    BLOCK_SUCCESS = 0,
    BLOCK_END_OF_FILE = 1,
    BLOCK_UNSUPPORTED_PAGE = 2,
    BLOCK_ERROR = 13
};

enum MachineType : uint8_t{
    MACHINE_48K,
    MACHINE_128K,
    MACHINE_UNKNOWN
};

enum Z80HeaderVersion : uint8_t {
    Z80_VERSION_UNKNOWN = 0,
    Z80_VERSION_1 = 1,
    Z80_VERSION_2 = 2,
    Z80_VERSION_3 = 3
};


namespace SnapZ80 {
    
	// 30-byte .Z80 Version 1 Header
struct __attribute__((packed)) Z80V1Header {
    uint8_t a, f;             // Bytes 0-1
    uint8_t c, b;             // Bytes 2-3
    uint8_t l, h;             // Bytes 4-5
    uint8_t pc_lo, pc_hi;     // Bytes 6-7
    uint8_t sp_lo, sp_hi;     // Bytes 8-9
    uint8_t i;                // Byte 10
    uint8_t r;                // Byte 11 (Low 7 bits)
    uint8_t flags1;           // Byte 12
    uint8_t e, d;             // Bytes 13-14 (Main DE)
    uint8_t c_prime, b_prime; // Bytes 15-16 (BC')
    uint8_t e_prime, d_prime; // Bytes 17-18 (DE')
    uint8_t l_prime, h_prime; // Bytes 19-20 (HL')
    uint8_t a_prime, f_prime; // Bytes 21-22 (AF')
    uint8_t iyl, iyh;         // Bytes 23-24
    uint8_t ixl, ixh;         // Bytes 25-26
    uint8_t iff1;             // Byte 27
    uint8_t iff2;             // Byte 28
    uint8_t flags2;           // Byte 29
};
static_assert(sizeof(Z80V1Header) == 30, "Z80V1Header must be exactly 30 bytes");


// Z80HeaderInfo: internal working structure - does not map to the Z80Snapshot formats
struct Z80HeaderInfo {
	Z80HeaderVersion version = Z80_VERSION_UNKNOWN;
	uint8_t pc_low = 0;
	uint8_t pc_high = 0;
	uint8_t hw_mode = 0;
	uint8_t pagingValue = 0;  // Last write to 7FFD (128K snapshots)
	bool isV1Compressed = false;
	uint32_t v1PayloadLength = 0;
	Z80V1Header headerV1Data;
};

MachineType getMachineDetails(uint8_t version, uint8_t hwMode);

// Validate, convert and launch a .Z80 snapshot (v1/v2/v3, 48K and 128K).
// Shows a load error (and returns) if the file is invalid or unsupported.
void load(FatFile* pFile);

}

#endif
