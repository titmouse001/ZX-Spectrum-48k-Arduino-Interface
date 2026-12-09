#include <stdint.h>
#include "SnapZ80.h"
#include "Snapshot.h"
#include "BufferManager.h"
#include "Z80Bus.h"
#include "PacketTypes.h"
#include "Utils.h"

/*
 *******************************************************************
 * The .z80 format is rather unqiue - here's what I've found online:
 *******************************************************************
 * Z80 Snapshot Format Summary
 *
 * The .z80 format is a memory snapshot of the ZX Spectrum and is widely supported by emulators.
 * It cannot reproduce original tape content but allows near-instant loading.
 *
 * Versions:
 * v1 - 48K only, 30-byte header + compressed RAM (ED ED xx yy for repeated bytes >= 5)
 * v2/v3 - 30-byte base header (PC=0 signals v2/v3) + extended header (23 bytes for v2, 54/55 for v3)
 *
 * Compression:
 * ED ED xx yy -> repeat yy, xx times (only for runs >= 5)
 * ED sequences are encoded even if shorter (e.g., ED ED -> ED ED 02 ED)
 * End marker (v1 only): 00 ED ED 00
 *
 * v2/v3 add:
 * - More machine types (128K, +2A, Pentagon, etc.)
 * - Extended metadata (AY registers, T states, joystick config, paging info)
 * - Memory stored as blocks: [2-byte length][1-byte page][data]
 * - Length 0xFFFF = uncompressed 16K
 * - Pages vary by machine type (e.g., 48K: pages 4,5,8; 128K: 3-10)
 *
 * Notes:
 * - Bit 5 of byte 12 in v1 = compression flag (ignored in v2/v3)
 * - Hardware type defined at byte 34 of extended header
 * - No end marker for v2/v3 blocks
 *
 * https://worldofspectrum.org/faq/reference/z80format.htm
 */

namespace SnapZ80 {

namespace {

constexpr uint16_t UNCOMPRESSED_FLAG = 0xFFFF;   // block length marker: raw 16K page follows
constexpr uint16_t PAGE_SIZE_16K     = 0x4000;
constexpr uint8_t  RLE_TX_SIZE       = 255;      // max bytes per TransferPacket
constexpr uint32_t RAM_48K_SIZE      = 0xC000;

static_assert(FILE_READ_BUFFER_SIZE <= 255, "size must fit in uint8_t");

// V1 end-of-data marker
const uint8_t END_MARKER[] = { 0x00, 0xED, 0xED, 0x00 };
constexpr uint8_t MARKER_SIZE = sizeof(END_MARKER);

// A block's stored length -> number of payload bytes in the file
inline uint16_t blockPayloadLength(uint16_t storedLen) {
  return (storedLen == UNCOMPRESSED_FLAG) ? PAGE_SIZE_16K : storedLen;
}

// ------------------------------------------------------------------------------------
// Header parsing
// ------------------------------------------------------------------------------------
Z80HeaderVersion readZ80Header(FatFile* pFile, Z80HeaderInfo* info) {
  info->version = Z80_VERSION_UNKNOWN;
  Z80V1Header* v1 = &info->headerV1Data;

  if (pFile->read(v1, sizeof(Z80V1Header)) != sizeof(Z80V1Header)) return Z80_VERSION_UNKNOWN;

  // V1: PC is stored in the base header (non-zero)
  if (v1->pc_lo || v1->pc_hi) {
    info->pc_low = v1->pc_lo;
    info->pc_high = v1->pc_hi;
    info->hw_mode = 0;
    info->isV1Compressed = (v1->flags1 & 0x20) != 0;
    info->version = Z80_VERSION_1;
    return Z80_VERSION_1;
  }

  // V2/V3: PC == 0, followed by [len lo, len hi, PC lo, PC hi, hw mode] then the rest of the extended header
  uint8_t ext[6];
  if (pFile->read(ext, sizeof(ext)) != sizeof(ext)) return Z80_VERSION_UNKNOWN;

  const uint16_t extLen = ext[0] | ((uint16_t)ext[1] << 8);
  if (extLen < 4) return Z80_VERSION_UNKNOWN;

  if (extLen > 4 && !pFile->seekCur(extLen - 4)) return Z80_VERSION_UNKNOWN;

  info->pc_low = ext[2 + Z80_EXT_PC_LOW];
  info->pc_high = ext[2 + Z80_EXT_PC_HIGH];
  info->hw_mode = ext[2 + Z80_EXT_HW_MODE];
  info->pagingValue = ext[2 + Z80_EXT_7FFD_PORT];
  info->isV1Compressed = false;
  info->version = (extLen == Z80_V2_HEADERLENGTH) ? Z80_VERSION_2 : Z80_VERSION_3;
  return info->version;
}

// ------------------------------------------------------------------------------------
// Validation
// ------------------------------------------------------------------------------------

// Length of the V1 RLE payload (excluding the 00 ED ED 00 marker), or 0 if not found.
// Leaves the file positioned at start_pos on success.
uint32_t locateV1Terminator(FatFile* pFile, uint32_t startPos) {
  const uint32_t fileSize = pFile->fileSize();

  // Quick check: most valid V1 files end with the 4-byte marker
  if (fileSize >= startPos + MARKER_SIZE) {
    const uint32_t endPos = fileSize - MARKER_SIZE;
    uint8_t tail[MARKER_SIZE];
    if (pFile->seekSet(endPos) && pFile->read(tail, MARKER_SIZE) == MARKER_SIZE &&
        memcmp(tail, END_MARKER, MARKER_SIZE) == 0) {
      return pFile->seekSet(startPos) ? (endPos - startPos) : 0;
    }
  }

  // Fallback: full scan (trailing junk or early termination)
  if (!pFile->seekSet(startPos)) return 0;

  const uint16_t mark = BufferManager::getMark();
  uint8_t* buf = BufferManager::allocate(FILE_READ_BUFFER_SIZE);
  uint8_t state = 0;  // number of marker bytes matched so far
  uint32_t pos = startPos;
  uint32_t length = 0;

  while (!length) {
    const int16_t n = pFile->read(buf, FILE_READ_BUFFER_SIZE);
    if (n <= 0) break;
    for (int16_t i = 0; i < n; i++) {
      pos++;
      if (buf[i] == END_MARKER[state]) {
        if (++state == MARKER_SIZE) {
          length = (pos - MARKER_SIZE) - startPos;
          break;
        }
      } else {
        state = (buf[i] == END_MARKER[0]) ? 1 : 0;
      }
    }
  }
  BufferManager::freeToMark(mark);

  return (length && pFile->seekSet(startPos)) ? length : 0;
}

// V2/V3: walk every [len:2][page:1][payload] block to make sure the file isn't truncated
bool validateBlocks(FatFile* pFile, bool is128K) {
  uint8_t pageMask = 0;
  while (pFile->available()) {
    uint8_t hdr[3];
    if (pFile->read(hdr, sizeof(hdr)) != sizeof(hdr)) return false;
    const uint16_t storedLen = hdr[0] | ((uint16_t)hdr[1] << 8);
    if (is128K && hdr[2] >= 3 && hdr[2] <= 10) {
      const uint8_t mask = (uint8_t)(1U << (hdr[2] - 3));
      if (pageMask & mask) return false;
      pageMask |= mask;
    }
    if (!pFile->seekCur(blockPayloadLength(storedLen))) return false;
  }
  // A 128K snapshot must contain all eight RAM banks (pages 3 to 10).
  return !is128K || pageMask == 0xFF;
}

// Fills in v1PayloadLength for compressed V1 files. File position is restored.
bool checkZ80FileValidity(FatFile* pFile, Z80HeaderInfo* info,
                          const __FlashStringHelper** reason) {
  const MachineType machine = getMachineDetails(info->version, info->hw_mode);
  if (machine == MACHINE_UNKNOWN) return false;
  if (machine == MACHINE_128K && !Z80Bus::has128KBanking()) {
    *reason = F("Requires 128K Spectrum");
    return false;
  }

  const uint32_t startPos = pFile->curPosition();
  bool ok;

  if (info->version >= Z80_VERSION_2) {
    ok = validateBlocks(pFile, machine == MACHINE_128K);
  } else if (info->isV1Compressed) {
    info->v1PayloadLength = locateV1Terminator(pFile, startPos);
    // decodeRLE tracks its source length in 16 bits, so refuse (rather than truncate) anything larger
    ok = info->v1PayloadLength > 0 && info->v1PayloadLength <= 0xFFFF;
  } else {
    ok = pFile->fileSize() >= (RAM_48K_SIZE + sizeof(Z80V1Header));
  }

  pFile->seekSet(startPos);
  return ok;
}

// ------------------------------------------------------------------------------------
// Sending RAM to the Spectrum
// ------------------------------------------------------------------------------------

// Uncompressed data -> Spectrum
bool sendRawBytes(FatFile* pFile, uint16_t length, uint16_t address) {
  const uint16_t mark = BufferManager::getMark();
  uint8_t* buf = BufferManager::allocate(FILE_READ_BUFFER_SIZE);

  while (length) {
    uint8_t n = (length > FILE_READ_BUFFER_SIZE) ? (uint8_t)FILE_READ_BUFFER_SIZE : (uint8_t)length;
    const int16_t r = pFile->read(buf, n);
    if (r <= 0) break;  // read error / unexpected EOF
    n = (uint8_t)r;
    TransferPacket header(address, n);
    Z80Bus::sendBytes8((uint8_t*)&header, sizeof(TransferPacket));
    Z80Bus::sendBytes8(buf, n);
    address += n;
    length -= n;
  }

  BufferManager::freeToMark(mark);
  return length == 0;
}

// Z80 RLE block -> Spectrum. Format: "ED ED [count] [value]" = repeat value, count times.
// Returns false on a read error or a run that is cut off by the end of the block.
bool decodeRLE(FatFile* pFile, uint16_t sourceLength, uint16_t address) {
  const uint16_t mark = BufferManager::getMark();
  uint8_t* fileBuf = BufferManager::allocate(FILE_READ_BUFFER_SIZE);
  uint8_t* txBuf = BufferManager::allocate(RLE_TX_SIZE);

  uint8_t txPos = 0;
  uint8_t bufPos = 0, bufLen = 0;
  uint16_t consumed = 0;
  bool ok = true;

  // Buffered SD reads (never reads past this block's source length)
  auto nextByte = [&]() -> uint8_t {
    if (consumed >= sourceLength) { ok = false; return 0; }
    if (bufPos >= bufLen) {
      const uint16_t remaining = sourceLength - consumed;
      const int16_t r = pFile->read(fileBuf, remaining < FILE_READ_BUFFER_SIZE ? remaining : FILE_READ_BUFFER_SIZE);
      if (r <= 0) { ok = false; return 0; }
      bufLen = (uint8_t)r;
      bufPos = 0;
    }
    consumed++;
    return fileBuf[bufPos++];
  };

  // Send pending literal bytes
  auto flush = [&]() {
    if (txPos) {
      TransferPacket header(address, txPos);
      Z80Bus::sendBytes8((uint8_t*)&header, sizeof(TransferPacket));
      Z80Bus::sendBytes8(txBuf, txPos);
      address += txPos;
      txPos = 0;
    }
  };

  auto literal = [&](uint8_t b) {
    txBuf[txPos++] = b;
    if (txPos >= RLE_TX_SIZE) flush();
  };

  while (ok && consumed < sourceLength) {
    const uint8_t b1 = nextByte();
    if (b1 != 0xED) { literal(b1); continue; }

    // An ED as the very last byte of the block is just data
    if (consumed >= sourceLength) { literal(0xED); break; }

    const uint8_t b2 = nextByte();
    if (b2 != 0xED) {  // lone ED followed by something else: both are literals
      literal(0xED);
      literal(b2);
      continue;
    }

    // ED ED [count] [value]
    const uint8_t count = nextByte();
    const uint8_t value = nextByte();
    if (!ok) break;

    flush();
    if (count) {
      // NOTE: address includes the count because the Z80 routine fills backwards.
      Fill8Packet header(address + count, count, value);
      Z80Bus::sendBytes8((uint8_t*)&header, sizeof(Fill8Packet));
      address += count;
    }
  }

  flush();  // leftover literals
  BufferManager::freeToMark(mark);
  return ok;
}

// V2/V3: stream one 48K or 128K page; ROM and unused pages are skipped.
BlockReadResult readAndWriteBlock(FatFile* pFile, bool is128K, uint8_t pagingValue) {
  uint8_t hdr[3];  // stored length (2 bytes), page number (1 byte)
  if (pFile->read(hdr, sizeof(hdr)) != sizeof(hdr)) {
    return pFile->available() ? BLOCK_ERROR : BLOCK_END_OF_FILE;
  }

  const uint16_t storedLen = hdr[0] | ((uint16_t)hdr[1] << 8);
  uint16_t address;
  if (is128K) {
    if (hdr[2] < 3 || hdr[2] > 10) {
      return pFile->seekCur(blockPayloadLength(storedLen)) ? BLOCK_UNSUPPORTED_PAGE : BLOCK_ERROR;
    }
    // Z80 pages 3..10 are RAM banks 0..7. Map each into the $C000 window.
    // Keep the ROM and display selections, but don't propagate the paging lock.
    Z80Bus::pageRam7FFD((pagingValue & 0x18) | (hdr[2] - 3));
    address = 0xC000;
  } else {
    switch (hdr[2]) {
      case 8: address = 0x4000; break;
      case 4: address = 0x8000; break;
      case 5: address = 0xC000; break;
      default:
        return pFile->seekCur(blockPayloadLength(storedLen)) ? BLOCK_UNSUPPORTED_PAGE : BLOCK_ERROR;
    }
  }

  const bool ok = (storedLen == UNCOMPRESSED_FLAG) ? sendRawBytes(pFile, PAGE_SIZE_16K, address)
                                                    : decodeRLE(pFile, storedLen, address);
  return ok ? BLOCK_SUCCESS : BLOCK_ERROR;
}

// Send all of the snapshot's RAM (the file must be positioned just after the header)
bool sendMemory(FatFile* pFile, const Z80HeaderInfo& info) {
  if (info.version >= Z80_VERSION_2) {
    const bool is128K = getMachineDetails(info.version, info.hw_mode) == MACHINE_128K;
    BlockReadResult r;
    do {
      r = readAndWriteBlock(pFile, is128K, info.pagingValue);
    } while (r == BLOCK_SUCCESS || r == BLOCK_UNSUPPORTED_PAGE);

    const bool ok = r == BLOCK_END_OF_FILE;
    if (is128K) Z80Bus::pageRam7FFD(ok ? info.pagingValue : 0x00);
    return ok;
  }

  return info.isV1Compressed ? decodeRLE(pFile, (uint16_t)info.v1PayloadLength, ZX_SCREEN_ADDRESS_START)
                             : sendRawBytes(pFile, ZX_SPECTRUM_48K_TOTAL_MEMORY, ZX_SCREEN_ADDRESS_START);
}

// ------------------------------------------------------------------------------------
// .z80 -> .sna register conversion
// ------------------------------------------------------------------------------------
void convertHeaderToSna(const Z80HeaderInfo& info, Z80Registers* regs) {
  const Z80V1Header* z = &info.headerV1Data;
  SNAHeader* s = &regs->header;

  s->i = z->i;
  s->l_prime = z->l_prime;  s->h_prime = z->h_prime;
  s->e_prime = z->e_prime;  s->d_prime = z->d_prime;
  s->c_prime = z->c_prime;  s->b_prime = z->b_prime;
  s->f_prime = z->f_prime;  s->a_prime = z->a_prime;
  s->l = z->l;  s->h = z->h;
  s->e = z->e;  s->d = z->d;
  s->c = z->c;  s->b = z->b;
  s->iyl = z->iyl;  s->iyh = z->iyh;
  s->ixl = z->ixl;  s->ixh = z->ixh;
  s->iff2 = z->iff1;                                         // active interrupt flip-flop
  s->r = (z->r & 0x7F) | ((z->flags1 & 0x01) << 7);          // 7-bit R + bit 7 from flags1
  s->f = z->f;  s->a = z->a;
  s->sp_lo = z->sp_lo;  s->sp_hi = z->sp_hi;
  s->im = z->flags2 & 0x03;
  s->borderCol = (z->flags1 >> 1) & 0x07;

  regs->pc_lo = info.pc_low;
  regs->pc_hi = info.pc_high;
}

// Scrape the first bytes of screen RAM back from the Spectrum. Easier than tracking them in
// the source file, as the .z80 data is compressed.
void readScreenStartBytes(uint8_t* out) {
  RequestSendDataPacket pkt(Snapshot::TEMP_STACK_SIZE, ZX_SCREEN_ADDRESS_START);
  Z80Bus::sendBytes8((uint8_t*)&pkt, sizeof(pkt));
  for (uint8_t i = 0; i < Snapshot::TEMP_STACK_SIZE; i++) out[i] = Z80Bus::get_IO_Byte();
}

}  // namespace

MachineType getMachineDetails(uint8_t version, uint8_t hwMode) {
  switch (version) {
    case Z80_VERSION_1:
      return MACHINE_48K;  // V1 is implicitly 48K
    case Z80_VERSION_2:
      if (hwMode <= 2) return MACHINE_48K;
      if (hwMode <= 4) return MACHINE_128K;
      break;
    case Z80_VERSION_3:
      if (hwMode <= 3) return MACHINE_48K;
      if (hwMode <= 6) return MACHINE_128K;
      break;
  }
  return MACHINE_UNKNOWN;
}

// .z80 files are converted on the fly to reuse the existing ".SNA" launch path.
//
// NOTE: V2/V3 snapshots captured while a game was abusing the stack pointer can still crash
// due to this z80 -> sna conversion.
void load(FatFile* pFile) {
  Z80HeaderInfo info;

  const __FlashStringHelper* reason = nullptr;
  if (readZ80Header(pFile, &info) == Z80_VERSION_UNKNOWN ||
      !checkZ80FileValidity(pFile, &info, &reason)) {
    Snapshot::showLoadError(pFile, reason);
    return;
  }

  const uint16_t mark = BufferManager::getMark();
  Z80Registers* regs = (Z80Registers*)BufferManager::allocate(sizeof(Z80Registers));
  regs->Z80Snapshot = true;

  Snapshot::setTempStack();  // before any snapshot data is sent
  const bool ok = sendMemory(pFile, info);

  uint8_t damagedScreenBytes[Snapshot::TEMP_STACK_SIZE];
  readScreenStartBytes(damagedScreenBytes);

  if (!ok) {
    Snapshot::abortLoad(pFile, damagedScreenBytes, mark);
    return;
  }

  convertHeaderToSna(info, regs);
  Snapshot::launch(regs, damagedScreenBytes, mark);
}

}  // namespace SnapZ80
