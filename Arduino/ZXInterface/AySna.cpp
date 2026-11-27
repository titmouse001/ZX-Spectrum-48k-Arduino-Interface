#include "AySna.h"

#include <Arduino.h>
#include <string.h>

#include "BufferManager.h"
#include "Constants.h"
#include "PacketTypes.h"
#include "SdCardSupport.h"  // FatFile
#include "Utils.h"          // SNAHeader and Z80Registers
#include "Z80Bus.h"

// AYMake docs say:  "Originally this format was supporting on Amiga's
// DeliTracker (DeliAY plug-in).
//                    Therefore, all word data is in Motorola order (from hi to
//                    low). Also, all pointers are signed and relative (from
//                    current position in file to pointed data). So, AY-file is
//                    sequences of records. First record is header."  (see EOF
//                    for full doc)

namespace {

constexpr uint16_t RAM_START = 0x4000;
constexpr uint16_t TEMP_STACK_END =
    0x4003;  // $4000-$4002 are restored after launch
constexpr uint16_t STUB_ADDR = 0x5B00;
constexpr uint8_t CHUNK = FILE_READ_BUFFER_SIZE;

const uint8_t STUB_IM1[] PROGMEM = {
    0xF3,              // DI
    0xCD, 0x00, 0x00,  // CALL INIT
    0xED, 0x56,        // IM 1
    0xFB,              // EI
    0x76,              // HALT
    0xCD, 0x00, 0x00,  // CALL INTERRUPT
    0x18, 0xF9         // JR back to EI
};

const uint8_t STUB_IM2[] PROGMEM = {
    0xF3,              // DI
    0xCD, 0x00, 0x00,  // CALL INIT
    0xED, 0x5E,        // IM 2
    0xFB,              // EI
    0x76,              // HALT
    0x18, 0xFC         // JR back to EI
};

struct Tune {
  uint32_t blocks;
  uint16_t sp, init, intr;
  uint8_t hi, lo;
};

struct Block {
  uint32_t data;
  uint16_t address, length;
};

bool readAt(FatFile* f, uint32_t pos, void* dst, uint8_t n) {
  return f->seekSet(pos) && f->read(dst, n) == n;
}

// AY file: big-endian to little-endian
bool be16At(FatFile* f, uint32_t pos, uint16_t& value) {
  uint8_t b[2];
  if (!readAt(f, pos, b, 2)) return false;
  value = ((uint16_t)b[0] << 8) | b[1];
  return true;
}

// NOTE: AY pointers are signed 16-bit offsets relative to the pointer itself!
bool relAt(FatFile* f, uint32_t pos, uint32_t& target) {
  uint16_t raw;
  if (!be16At(f, pos, raw)) {
    return false;
  }
  int32_t result = (int32_t)pos + (int16_t)raw;
  if (result < 0) {
    return false;
  }
  target = (uint32_t)result;
  return true;
}

// -----------------------------------------------------------------------------
// parseDefaultSong
//
// Parses the header and one selected song of a ZXAYEMUL file (spec reproduced
// at the bottom of AySna.cpp).  All multi-byte fields are Motorola-order
// (big-endian); every pointer is a SIGNED 16-bit offset relative to its own
// location in the file.
//
// Several header fields use ZERO as a sentinel rather than as a real value:
//
//   * Init==0 ->  no init routine; call the first block's load address instead (spec step 'e').
//
//   * Inter==0 -> no IM1 handler - the tune either provides its own IM2 ISR or doesn't need
//                 one (spec steps 'f'/'g'). Caller turns this into "use the IM2 stub".
//
//  So the check 'if (!t.init) t.init=firstBlock;' is a format translation, NOT a null-check.
// -----------------------------------------------------------------------------
bool parseDefaultSong(FatFile* f, Tune& t, uint16_t& firstBlock) {
  constexpr uint8_t HDR = 18;  // ZXAYEMUL header size

  uint32_t songTable, descriptor;
  int32_t p_off, b_off, p_pos, b_pos;
  uint8_t song;
  uint16_t mark = BufferManager::getMark();
  uint8_t* h = BufferManager::allocate(HDR);
  // if (!h) return false;   // need flash ram ... failing hard!

  // Header layout (ZXAYEMUL = FileID 'ZXAY' + TypeID 'EMUL'):
  //   0..7   signature
  //   8..9   FileVersion  (unused here)
  //   10     PlayerVersion (unused - we behave as v3, spec notes at bottom)
  //   11..12 PSpecialPlayer (unused - only one known file, Patrik Rak)
  //   13..14 PAuthor  rel-pointer
  //   15..16 PMisc    rel-pointer
  //   17     NumOfSongs   (n-1)
  //   18     FirstSong    (n-1)
  //   ...    PSongsStructure rel-pointer
  if (!readAt(f, 0, h, HDR)) goto _fail;
  if (memcmp(h, "ZXAYEMUL", 8) != 0) goto _fail;

  // NumOfSongs and FirstSong are both stored as (n-1). 
  song = h[17];
  if (song > h[16]) song = 0;

  // PSongsStructure points to an array of (PSongName, PSongData) pairs, one
  // per song.  Each is a signed relative offset.  We need the PSongData of song 
  // so:  songTable + 4*song     -> PSongName for song
  //      songTable + 4*song + 2 -> PSongData for song  (== descriptor)
  if (!relAt(f, 18, songTable) || !relAt(f, songTable + 4UL * song + 2, descriptor))
    goto _fail;

  // --- TSongData (EMUL only) ---------------------------------------------
  //   +0..3   AChan,BChan,CChan,Noise  — Amiga channel mapping, unused
  //   +4..5   SongLength  (1/50 s)     — unused
  //   +6..7   FadeLength  (1/50 s)     — unused
  //   +8      HiReg     — loaded into AF',HL',DE',BC',IX,IY high bytes
  //   +9      LoReg     — loaded into AF ,HL ,DE ,BC ,IX,IY low  bytes
  //   +10..11 PPoints    rel-ptr to TPoints  (SP, INIT, INTERRUPT)
  //   +12..13 PAddresses rel-ptr to block list
  if (!readAt(f, descriptor + 8, h, 6)) goto _fail;

  t.hi = h[0];
  t.lo = h[1];

  // PPoints / PAddresses are signed, relative to *their own* file offsets.
  // Compute each target and reject negatives.
  p_off = (int16_t)(((uint16_t)h[2] << 8) | h[3]);
  b_off = (int16_t)(((uint16_t)h[4] << 8) | h[5]);
  p_pos = (int32_t)(descriptor + 10) + p_off;
  b_pos = (int32_t)(descriptor + 12) + b_off;
  if (p_pos < 0 || b_pos < 0) goto _fail;
  t.blocks = (uint32_t)b_pos;

  // --- TPoints: Stack / Init / Inter -------------------------------------
  if (!readAt(f, (uint32_t)p_pos, h, 6)) goto _fail;
  t.sp   = ((uint16_t)h[0] << 8) | h[1];   // SP to load before CALL Init
  t.init = ((uint16_t)h[2] << 8) | h[3];   // 0 == "use first block address"
  t.intr = ((uint16_t)h[4] << 8) | h[5];   // 0 == "tune owns interrupts"

  // --- Block list ---------------------------------------------------------
  // t.blocks points at { Address, Length, Offset } triples terminated by a
  // zero Address word.  The first triple tells us the load address of the
  // very first block - that is what "Init == 0" resolves to.
  if (!be16At(f, t.blocks, firstBlock) || !firstBlock) goto _fail;

  // Spec step 'e': Init == 0 -> call the first block's address instead
  if (!t.init) t.init = firstBlock;

  BufferManager::freeToMark(mark);
  return true;

_fail:
  BufferManager::freeToMark(mark);
  return false;
}

// Sketch uses 30138 bytes (98%) of program storage space. Maximum is 30720
// bytes. above now uses : Sketch uses 30276 bytes (98%) of program storage
// space. Maximum is 30720 bytes.

// bool parseDefaultSong(FatFile* f, Tune& t, uint16_t& firstBlock) {
//   uint8_t h[18];
//  //if (!readAt(f, 0, h, sizeof(h)) || memcmp(h, "ZXAYEMUL", 8) != 0) return
//  false;
//   if (!readAt(f, 0, h, sizeof(h))) return false;
//   if (memcmp(h, "ZXAYEMUL", 8) != 0) return false;
// //Sketch uses 30306 bytes (98%) of program storage space. Maximum is 30720
// bytes.

//   uint8_t song = h[17];
//   if (song > h[16]) {
//     song = 0;
//   }

//   uint32_t songTable, descriptor, points;
//   if (!relAt(f, 18, songTable) ||
//       !relAt(f, songTable + 4UL * song + 2, descriptor) ||
//       !relAt(f, descriptor + 10, points) ||
//       !relAt(f, descriptor + 12, t.blocks)) {
//     return false;
//   }

//   uint8_t regs[2];
//   if (!readAt(f, descriptor + 8, regs, 2) ||
//       !be16At(f, points, t.sp) ||
//       !be16At(f, points + 2, t.init) ||
//       !be16At(f, points + 4, t.intr) ||
//       !be16At(f, t.blocks, firstBlock)) {
//     return false;
//   }

//   t.hi = regs[0];
//   t.lo = regs[1];
//   if (!firstBlock) {
//     return false;
//   }
//   if (!t.init) t.init = firstBlock;
//   return true;
// }

bool nextBlock(FatFile* f, uint32_t& table, Block& b, bool& end) {
  uint8_t h[4];
  if (!readAt(f, table, h, 4)) return false;
  b.address = ((uint16_t)h[0] << 8) | h[1];
  if (!b.address) {
    end = true;
    return true;
  }
  b.length = ((uint16_t)h[2] << 8) | h[3];
  if (!relAt(f, table + 4, b.data)) {
    return false;
  }
  table += 6;
  end = false;
  return true;
}

void sendTransfer(uint16_t address, uint8_t* data, uint8_t length) {
  TransferPacket packet(address, length);
  Z80Bus::sendBytes8((uint8_t*)&packet, sizeof(packet));
  Z80Bus::sendBytes8(data, length);
}

bool streamBlock(FatFile* ay, const Block& b, uint8_t* buf,
                 uint8_t damaged[3]) {
  uint32_t address = b.address;
  uint32_t source = b.data;
  uint32_t remaining = b.length;

  // Drop ROM bytes. A block may begin in ROM and continue into RAM.
  if (address < RAM_START) {
    uint32_t skip = RAM_START - address;
    if (skip >= remaining) {
      return true;
    }
    address += skip;
    source += skip;
    remaining -= skip;
  }

  // 16-bit Spectrum address space ends at $FFFF.
  if (address >= 0x10000UL) return true;
  if (remaining > 0x10000UL - address) remaining = 0x10000UL - address;
  if (!remaining || !ay->seekSet(source)) return remaining == 0;

  while (remaining) {
    uint8_t n = remaining > CHUNK ? CHUNK : (uint8_t)remaining;
    if (ay->read(buf, n) != n) return false;

    // $4000-$4002 holds the interface's temporary data.
    // Keep original values, let launch restore those three bytes after
    // RestoreGameAndExecute.
    for (uint8_t i = 0; i < n; ++i) {
      uint32_t a = address + i;
      if (a >= RAM_START && a < TEMP_STACK_END) {
        damaged[a - RAM_START] = buf[i];
      }
    }

    uint32_t sendAt = address < TEMP_STACK_END ? TEMP_STACK_END : address;
    uint32_t skip = sendAt - address;
    if (skip < n)
      sendTransfer((uint16_t)sendAt, buf + skip, (uint8_t)(n - skip));

    address += n;
    remaining -= n;
  }
  return true;
}

void patch16(uint8_t* p, uint8_t offset, uint16_t value) {
  p[offset] = (uint8_t)value;
  p[offset + 1] = (uint8_t)(value >> 8);
}

void sendPlayer(const Tune& t, uint16_t sp, uint8_t* buf) {
  const bool im2 = t.intr == 0;
  const uint8_t size = im2 ? sizeof(STUB_IM2) : sizeof(STUB_IM1);
  memcpy_P(buf, im2 ? STUB_IM2 : STUB_IM1, size);
  patch16(buf, 2, t.init);
  if (!im2) patch16(buf, 9, t.intr);
  sendTransfer(STUB_ADDR, buf, size);

  // SNA PC is popped from the stack by Z80Bus::sendSnaHeader().
  buf[0] = STUB_ADDR & 0xFF;
  buf[1] = STUB_ADDR >> 8;
  sendTransfer(sp, buf, 2);
}

void buildHeader(const Tune& t, uint16_t sp, SNAHeader& h) {
  memset(&h, 0, sizeof(h));
  uint8_t* bytes = (uint8_t*)&h;
  for (uint8_t i = 0; i < 9; ++i) {
    bytes[1 + 2 * i] = t.lo;
    bytes[2 + 2 * i] = t.hi;
  }
  h.f = t.lo;
  h.a = t.hi;
  h.sp_lo = (uint8_t)sp;
  h.sp_hi = (uint8_t)(sp >> 8);
  h.im = t.intr ? 1 : 2;
  h.borderCol = 0;
}

}  // namespace

// bool AySna::isAyFile(FatFile* f) {
//   uint16_t mark = BufferManager::getMark();
//   char* name = (char*)BufferManager::allocate(MAX_FILENAME_LEN);
//   size_t n = f->getName(name, MAX_FILENAME_LEN);
//   bool result = n >= 3 && name[n - 3] == '.' && (name[n - 2] | 0x20) == 'a'
//   && (name[n - 1] | 0x20) == 'y'; BufferManager::freeToMark(mark); return
//   result;
// }

// streamToSpectrum: Send ZX Spectrum AY Emulation (ZXAYEMUL) tunes to the
// speccy (AY blocks are sent in TransferPacket chunks)
bool AySna::streamToSpectrum(FatFile* ay, Z80Registers* regs,
                             uint8_t damagedScreenBytes[3]) {
  Tune t;
  uint16_t firstBlock;
  if (!parseDefaultSong(ay, t, firstBlock)) return false;

  const bool im2 = t.intr == 0;
  const uint16_t stubEnd = STUB_ADDR + (im2 ? sizeof(STUB_IM2) : sizeof(STUB_IM1));
  uint16_t spBase = t.sp;
  if (spBase < 0x4005 || (spBase >= STUB_ADDR - 1 && spBase <= stubEnd + 16)) {
    spBase = 0xFF00;
  }
  const uint16_t sp = spBase - 2;

  uint16_t mark = BufferManager::getMark();
  uint8_t* buf = BufferManager::allocate(CHUNK);

  damagedScreenBytes[0] = damagedScreenBytes[1] = damagedScreenBytes[2] = 0;

  // Leave $4000-$4002 as it holds the tiny working stack. (... hmmm , can
  // probably clear it at this point as not used yet)
  Z80Bus::sendFillCommand(TEMP_STACK_END, (uint16_t)(0x10000UL - TEMP_STACK_END), 0);

  uint32_t table = t.blocks;
  Block b;
  bool end = false;
  bool any = false;
  while (!end) {
    if (!nextBlock(ay, table, b, end)) {
      BufferManager::freeToMark(mark);
      return false;
    }
    if (!end) {
      any = true;
      if (!streamBlock(ay, b, buf, damagedScreenBytes)) {
        BufferManager::freeToMark(mark);
        return false;
      }
    }
  }
  if (!any) {
    BufferManager::freeToMark(mark);
    return false;
  }

  sendPlayer(t, sp, buf);
  buildHeader(t, sp, regs->header);
  regs->Z80Snapshot =
      false;  // SNA PC is fetched from [SP] by RestoreGameAndExecute.
  regs->pc_lo = regs->pc_hi = 0;
  BufferManager::freeToMark(mark);
  return true;
}

/*
AY-file specifications.
-----------------------

This is text from readme.txt of Micro Speccy (an AY-files player)

- AY-file format (thanks to Patrik Rak for help).

  Originally this format was supporting on Amiga's DeliTracker (DeliAY plug-in).
  Therefore, all word data is in Motorola order (from hi to low). Also, all
  pointers are signed and relative (from current position in file to pointed
  data). So, AY-file is sequences of records. First record is header. Here you
  are:

  TAYFileHeader=packed record
   FileID,			//'ZXAY'
   TypeID:longword;		//'EMUL'
   FileVersion,			//Version of song file (release version)
   PlayerVersion:byte;		//Required player version. Micro Speccy
                                //works as player of version 3.
                                //Now available values:
                                //0       Use zero, if you do not
                                //        know what player version
                                //        you need
                                //All other player versions and short
                                //description of these players next:
                                //1       initial player version
                                //2       first 256 bytes is
                                //        filled with 0xC9 (ret),
                                //        not just last init byte
                                //3       PC rewrite, different
                                //        Z80 init routine, full
                                //        Z80 emulation, supports
                                //        48k tunes.
   PSpecialPlayer,		//It's for tunes which contained "custom
                                //player" in m68k assembly. As Patrik Rak
                                //is saying, exists only one AY-file of this
                                //kind. So, can be simply ignored.
   PAuthor,PMisc:smallint;	//Relative pointers to the
                                //Author and Misc NTStrings
   NumOfSongs,FirstSong:byte;	//Number of songs and first song values, both
                                //are decreased by 1
   PSongsStructure:smallint;	//Relative pointer to song structure
  end;

  Next is song structure (repeated NumOfSongs + 1 times):

  TSongStructure=packed record
   PSongName,PSongData:smallint;//Relative pointers to NTStr song
                                //name and song data
   end;

  All described above is rightly for any AY-file. Following data only for
  TypeID = 'EMUL'. Next is song data:

  TSongData=packed record
   AChan,BChan,
   CChan,Noise:byte;		//These are actually four bytes which specify
                                //which Amiga channels will play which AY
                                //channel (A,B,C and Noise, respectively). The
                                //legal value is any permutation of 0,1,2,3.
                                //The most common is 0,1,2,3. Not used in
                                //Micro Speccy, of course
   SongLength:word;		//Song duration in 1/50 of second. If ZERO then
                                //length is unknown (infinitely). Not used in
                                //Micro Speccy
   FadeLength:word;		//Duration of volume fade after end of song in
                                //1/50 of second. Not used in Micro Speccy
   HiReg,LoReg:byte;		//HiReg and LoReg for all common registers:
                                //AF,AF',HL,HL',DE,DE',BC,BC',IX and IY
   PPoints,			//Relative pointer to points data
   PAddresses:smallint;		//Relative pointer to blocks data
  end;

  Next is points data:

  TPoints = packed record
   Stack,Init,Inter:word;	//Values for SP, INIT and INTERRUPT addresses
  end;

  Next is blocks data (words, offsets are signed):

      Address1			//Address of 1st block in Z80 memory
      Length1			//Length of 1st block
      Offset1			//Relative offset in AY-file to this block
      Address2                  //and for 2nd block
      Length2
      Offset2
      ...
      AddressN			//and for Nth (last) block
      LengthN
      OffsetN
      ENDWORD                   //ZERO word (end of blocks data)
                                //so block can't have ZERO
                                //address

  Notes from Patrik Rak:
  The word values should be always aligned at 2 byte offsets. Otherwise the
  DeliAY will crash (it's the limitation of the m68000).

  In case Address+Length > 65536, DeliAY decreases the size to make it
  == 65536.

  From me:
  In case CurrPositionInAYFile+Offset+Length > AYFileSize, MicroSpeccy
  and AYPlay decreases the size to make it == AYFileSize. I must to say,
  that if it is then this is broken AY-file. But there are many that ones
  in the world.

- How player of version 3 must play one of songs of AY File

    a) Fill #0000-#00FF range with #C9 value
    b) Fill #0100-#3FFF range with #FF value
    c) Fill #4000-#FFFF range with #00 value
    d) Place to #0038 address #FB value
    e) if INIT equal to ZERO then place to first CALL instruction address of
       first AY file block instead of INIT (see next f) and g) steps)
    f) if INTERRUPT equal to ZERO then place at ZERO address next player:

                DI
                CALL    INIT
        LOOP:	IM      2
                EI
                HALT
                JR      LOOP

    g) if INTERRUPT not equal to ZERO then place at ZERO address next player:

                DI
                CALL    INIT
        LOOP:	IM      1
                EI
                HALT
                CALL INTERRUPT
                JR      LOOP

    h) Load all blocks for this song
    i) Load all common lower registers with LoReg value (including AF
       register)
    j) Load all common higher registers with HiReg value
    k) Load into I register 3 (this player version)
    l) load to SP stack value from points data of this song
    m) Load to PC ZERO value
    n) Disable Z80 interrupts and set IM0 mode
    o) Emulate resetting of AY chip
    p) Start Z80 emulation

  As you can see, blocks of AY files can to rewrite standard player routine
  with own one. So, if you can not adapt some of tunes to standard player,
  you can write own player and place it at INIT address or even at 0x0001
  address (block of AY-file can be loaded at any address except 0x0000).



----



+---------+-----+------------------------------------------+--------------------------------------------+
| Offset  | Sz  | Field                                    | Mock value                                 |
+---------+-----+------------------------------------------+--------------------------------------------+
|     0-7 |   8 | "ZXAYEMUL"                               | -                                          |
|    8-15 |   8 | version + special + author + misc        | zeros; FileVer=1, PlayerVer=3              |
|      16 |   1 | NumOfSongs - 1                           | 0x01  (2 songs)                            |
|      17 |   1 | FirstSong - 1  (default tune)            | 0x00  -> Tune 1 (IM1)                      |
|   18-19 |   2 | PSongsStructure (rel to 18)              | +0x02 -> byte 20                           |
|   20-27 |   8 | song table: 2x {PSongName, PSongData}    | -                                          |
|   28-40 |  13 | "Tune 1 (IM1)\0"                         | -                                          |
|   41-53 |  13 | "Tune 2 (IM2)\0"                         | -                                          |
|   54-67 |  14 | Song 1 TSongData                         | HiReg=LoReg=0                              |
|   68-81 |  14 | Song 2 TSongData                         | HiReg=LoReg=0                              |
|   82-87 |   6 | Song 1 TPoints                           | SP=0xFF00 Init=0x8000 Intr=0x8010  IM1     |
|   88-93 |   6 | Song 2 TPoints                           | SP=0xFF00 Init=0x9000 Intr=0x0000  IM2     |
|  94-105 |  12 | Song 1 block list + terminator           | 1 block @ 0x8000, len 32                   |
| 106-117 |  12 | Song 2 block list + terminator           | 1 block @ 0x9000, len 24                   |
| 118-149 |  32 | Song 1 payload                           | F3 C9 + NOPs + C9 (RET @ 0x8010)           |
| 150-173 |  24 | Song 2 payload                           | F3 ED 5E FB C9 (DI; IM 2; EI; RET)         |
+---------+-----+------------------------------------------+--------------------------------------------+

*/