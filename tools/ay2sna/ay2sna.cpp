// AY file to 48K .SNA file (supports IM1 or IM2)
// Usage: ay2sna file.ay [song_number] [output.sna] 
//        (song numbers start at 0)

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int STUB_ADDR = 0x5B00;

// IM 1 stub (13 bytes): DI; CALL INIT; IM 1; loop: EI; HALT; CALL INTR; JR loop
constexpr std::array<uint8_t, 13> STUB_IM1 = {
    0xF3,
    0xCD, 0x00, 0x00, // CALL INIT (operand at offsets 2..3)
    0xED, 0x56,       // IM 1
    0xFB,             // EI (offset 6)
    0x76,             // HALT
    0xCD, 0x00, 0x00, // CALL INTR (operand at offsets 9..10)
    0x18, 0xF9        // JR -7 -> back to offset 6 (EI)
};

// IM 2 stub (10 bytes): DI; CALL INIT; IM 2; loop: EI; HALT; JR loop
constexpr std::array<uint8_t, 10> STUB_IM2 = {
    0xF3,
    0xCD, 0x00, 0x00, // CALL INIT (operand at offsets 2..3)
    0xED, 0x5E,       // IM 2
    0xFB,             // EI (offset 6)
    0x76,             // HALT
    0x18, 0xFC        // JR -4 -> back to offset 6 (EI)
};

constexpr int OFS_INIT = 2;
constexpr int OFS_INTR = 9;

struct Block {
    int addr = 0;
    int len  = 0;
    int off  = 0;
};

struct Tune {
    int song = 0;
    int n    = 1;
    int hi   = 0;
    int lo   = 0;
    int sp   = 0;
    int init = 0;
    int intr = 0;
    std::string name;
    std::vector<Block> blocks;
};

int be16(const std::vector<uint8_t>& b, size_t o) {
    return (static_cast<int>(b.at(o)) << 8) | static_cast<int>(b.at(o + 1));
}

int rel(const std::vector<uint8_t>& b, size_t o) {
    int v = be16(b, o);
    return static_cast<int>(o) + (v & 0x8000 ? v - 0x10000 : v);
}

std::string cstr(const std::vector<uint8_t>& b, size_t o) {
    size_t e = o;
    while (e < b.size() && b[e] != 0) ++e;
    return std::string(b.begin() + static_cast<std::ptrdiff_t>(o),
                       b.begin() + static_cast<std::ptrdiff_t>(e));
}

Tune parse(const std::vector<uint8_t>& data, int song) {
    if (data.size() < 20 || std::memcmp(data.data(), "ZXAYEMUL", 8) != 0) {
        throw std::runtime_error("not a ZXAYEMUL file");
    }

    Tune t;
    t.n = static_cast<int>(data[16]) + 1;

    if (song < 0) {
        song = static_cast<int>(data[17]);
    }
    if (song < 0 || song >= t.n) {
        song = 0;
    }
    t.song = song;

    size_t table = static_cast<size_t>(rel(data, 18));
    size_t e     = table + 4u * static_cast<size_t>(t.song);
    size_t d     = static_cast<size_t>(rel(data, e + 2));
    size_t pts   = static_cast<size_t>(rel(data, d + 10));
    size_t o     = static_cast<size_t>(rel(data, d + 12));

    while (true) {
        int a = be16(data, o);
        if (a == 0) break;
        int len = be16(data, o + 2);
        int off = rel(data, o + 4);
        if (off < 0 || len < 0 ||
            static_cast<size_t>(off) + static_cast<size_t>(len) > data.size()) {
            throw std::runtime_error("block extends past end of .AY file");
        }
        t.blocks.push_back({a, len, off});
        o += 6;
    }

    if (t.blocks.empty()) {
        throw std::runtime_error("no blocks in song");
    }

    t.name = cstr(data, static_cast<size_t>(rel(data, e)));
    t.hi   = static_cast<int>(data.at(d + 8));
    t.lo   = static_cast<int>(data.at(d + 9));
    t.sp   = be16(data, pts);
    t.init = be16(data, pts + 2);
    t.intr = be16(data, pts + 4);

    if (t.init == 0) {
        t.init = t.blocks.front().addr;
    }
    return t;
}

std::vector<uint8_t> build_ram(const std::vector<uint8_t>& data, const Tune& t) {
    const bool use_im2 = (t.intr == 0);
    const int stub_size = use_im2 ? static_cast<int>(STUB_IM2.size())
                                  : static_cast<int>(STUB_IM1.size());
    const int stub_end  = STUB_ADDR + stub_size;

    std::vector<uint8_t> ram(0x10000, 0);

    for (const auto& blk : t.blocks) {
        for (int i = 0; i < blk.len; ++i) {
            int dst = blk.addr + i;
            if (dst >= 0x4000 && dst < 0x10000) {
                ram[static_cast<size_t>(dst)] =
                    data[static_cast<size_t>(blk.off + i)];
            }
        }
        if (blk.addr < stub_end && blk.addr + blk.len > STUB_ADDR) {
            char msg[128];
            std::snprintf(msg, sizeof msg,
                          "block $%04X+%d collides with stub area $%04X..$%04X",
                          blk.addr, blk.len, STUB_ADDR, stub_end - 1);
            throw std::runtime_error(msg);
        }
    }

    auto patch16 = [&](int ofs, int val) {
        ram[static_cast<size_t>(STUB_ADDR + ofs)]     = static_cast<uint8_t>(val & 0xFF);
        ram[static_cast<size_t>(STUB_ADDR + ofs + 1)] = static_cast<uint8_t>((val >> 8) & 0xFF);
    };

    if (use_im2) {
        std::copy(STUB_IM2.begin(), STUB_IM2.end(),
                  ram.begin() + static_cast<std::ptrdiff_t>(STUB_ADDR));
        patch16(OFS_INIT, t.init);
    } else {
        std::copy(STUB_IM1.begin(), STUB_IM1.end(),
                  ram.begin() + static_cast<std::ptrdiff_t>(STUB_ADDR));
        patch16(OFS_INIT, t.init);
        patch16(OFS_INTR, t.intr);
    }

    return ram;
}

std::vector<uint8_t> build_sna(const Tune& t, std::vector<uint8_t>& ram) {
    const int stub_size = (t.intr == 0) ? static_cast<int>(STUB_IM2.size())
                                        : static_cast<int>(STUB_IM1.size());
    const int stub_end  = STUB_ADDR + stub_size;

    int sp_base = t.sp;
    if (sp_base == 0 || (sp_base >= STUB_ADDR && sp_base <= stub_end + 16)) {
        sp_base = 0xFF00;
    }

    int sp = (sp_base - 2) & 0xFFFF;
    if (sp >= 0x4000) {
        ram[static_cast<size_t>(sp)] = static_cast<uint8_t>(STUB_ADDR & 0xFF);
        if (sp + 1 < 0x10000) {
            ram[static_cast<size_t>(sp + 1)] = static_cast<uint8_t>((STUB_ADDR >> 8) & 0xFF);
        }
    }

    uint8_t hdr[27]{};
    int p = 0;
    auto put  = [&](int v)          { hdr[p++] = static_cast<uint8_t>(v & 0xFF); };
    auto pair = [&](int lo, int hi) { put(lo); put(hi); };

    put(0);                                       // I
    for (int i = 0; i < 9; ++i) pair(t.lo, t.hi); // HL', DE', BC', AF', HL, DE, BC, IY, IX
    put(0);                                       // IFF2 = 0 (DI until stub enables interrupts)
    put(0);                                       // R
    pair(t.lo, t.hi);                             // AF
    pair(sp & 0xFF, (sp >> 8) & 0xFF);            // SP
    put(t.intr == 0 ? 2 : 1);                     // IM mode
    put(0);                                       // Border = black

    std::vector<uint8_t> sna(hdr, hdr + 27);
    sna.insert(sna.end(),
               ram.begin() + 0x4000,
               ram.end());
    return sna;
}

bool is_digits(const char* s) {
    if (!s || !*s) return false;
    for (; *s; ++s) {
        if (!std::isdigit(static_cast<unsigned char>(*s))) return false;
    }
    return true;
}

std::string default_output(const std::string& path, int song) {
    std::string base = path;
    if (auto pos = base.find_last_of("/\\"); pos != std::string::npos) {
        base = base.substr(pos + 1);
    }
    if (auto dot = base.find_last_of('.'); dot != std::string::npos) {
        base = base.substr(0, dot);
    }
    return base + "_song" + std::to_string(song) + ".sna";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "ay2sna - converts an .AY file into a normal 48K .SNA snapshot.\n\n"
                    "Usage: ay2sna file.ay [song_number] [output.sna]   (song numbers start at 0)\n";
        return 1;
    }

    std::ifstream f(argv[1], std::ios::binary);
    if (!f) {
        std::cerr << "cannot open " << argv[1] << "\n";
        return 1;
    }

    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

    try {
        int song = -1;
        if (argc > 2 && is_digits(argv[2])) {
            song = std::stoi(argv[2]);
        }

        Tune t   = parse(data, song);
        auto ram = build_ram(data, t);
        auto sna = build_sna(t, ram);
        std::string out = (argc > 3) ? argv[3] : default_output(argv[1], t.song);
        std::ofstream of(out, std::ios::binary);
        if (!of) {
            std::cerr << "cannot create " << out << "\n";
            return 1;
        }
        of.write(reinterpret_cast<const char*>(sna.data()), static_cast<std::streamsize>(sna.size()));
        if (!of) {
            std::cerr << "write failed\n";
            return 1;
        }

        std::printf("%s: song %d/%d '%s'  INIT $%04X INT $%04X SP $%04X  [%s]\n",
                    out.c_str(), t.song, t.n - 1, t.name.c_str(), t.init, t.intr, t.sp,
                    t.intr != 0 ? "IM 1 / INTERRUPT driver" : "IM 2 driver (Tune uses its own handler)");

    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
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

*/