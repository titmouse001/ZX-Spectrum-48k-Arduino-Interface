#ifndef PACKET_TYPES_H
#define PACKET_TYPES_H

#include <stdint.h>
//#include "CommandRegistry.h"


// NOTE:  Z80 has Jump Table place at ORG $00D0
constexpr uint16_t CMD_BASE = 0x00D0;
// 3xn, each part of the jump table is 3 bytes e.g. 00D0:C34E01	-> JP 014E
constexpr uint16_t cmd_addr(uint8_t n) { return CMD_BASE + (3 * n); }

constexpr uint8_t  CMD_SetBorderColour=0;
constexpr uint8_t  CMD_TransmitKey=1;
constexpr uint8_t  CMD_Fill=2;
constexpr uint8_t  CMD_Transfer=3;
constexpr uint8_t  CMD_Copy=4;
constexpr uint8_t  CMD_Copy32=5;
constexpr uint8_t  CMD_VBL_Wait=6;
constexpr uint8_t  CMD_Stack=7;
constexpr uint8_t  CMD_Execute=8;
constexpr uint8_t  CMD_Fill8=9;
constexpr uint8_t  CMD_SendData=10;
constexpr uint8_t  CMD_Poke=11;
constexpr uint8_t  CMD_ClearAllRam=12;
constexpr uint8_t  CMD_ClearScreenAttributes=13;
constexpr uint8_t  CMD_ClearScreenBitmap=14;
constexpr uint8_t  CMD_PlayClick=15;
constexpr uint8_t  CMD_Copy32x7WithFixedStride=16;
constexpr uint8_t CMD_PageRam7FFD=17;
constexpr uint8_t CMD_Detect128K=18;

#define ASSERT_Z80_PACKET_SIZE(size,packet_type) \
    static_assert(sizeof(packet_type) == size, "Wrong packet size for Z80 assembly code")

struct __attribute__ ((packed)) BorderColour_Packet {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t value;
    
    BorderColour_Packet(uint8_t value) : 
                    cmd_high(cmd_addr(CMD_SetBorderColour) >> 8), 
                    cmd_low(cmd_addr(CMD_SetBorderColour) & 0xff), 
                    value(value)  {}
};
ASSERT_Z80_PACKET_SIZE(3,BorderColour_Packet);


struct  __attribute__ ((packed))  Poke_Packet {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t addr_high;
    uint8_t addr_low;
    uint8_t value;
    
    Poke_Packet(uint16_t addr, uint8_t value) : 
                    cmd_high(cmd_addr(CMD_Poke) >> 8), 
                    cmd_low(cmd_addr(CMD_Poke) & 0xff),
                    addr_high(static_cast<uint8_t>(addr >> 8)),
                    addr_low(static_cast<uint8_t>(addr & 0xFF)),
                    value(value) {}
};
ASSERT_Z80_PACKET_SIZE(5,Poke_Packet);


struct  __attribute__ ((packed))  ReceiveKeyboardPacket {
    uint8_t cmd_high;
    uint8_t cmd_low;
    
    ReceiveKeyboardPacket() : cmd_high(cmd_addr(CMD_TransmitKey) >> 8), 
                              cmd_low(cmd_addr(CMD_TransmitKey) & 0xff) {}
};
ASSERT_Z80_PACKET_SIZE(2,ReceiveKeyboardPacket);

// command_RestoreGameAndExecute
struct __attribute__ ((packed))  RestoreGameAndExecute {
    uint8_t cmd_high;
    uint8_t cmd_low;

    RestoreGameAndExecute() : cmd_high(cmd_addr(CMD_Execute) >> 8), 
                      cmd_low(cmd_addr(CMD_Execute) & 0xff) {}
};
ASSERT_Z80_PACKET_SIZE(2,RestoreGameAndExecute);

// CopyPacket: Unified with CMD_Transfer, CMD_Copy
struct  __attribute__ ((packed)) TransferPacket {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t amount;
    uint8_t dest_addr_high;
    uint8_t dest_addr_low;

    TransferPacket(){};

    TransferPacket(uint16_t address, uint8_t len) {
        cmd_high = static_cast<uint8_t>(cmd_addr(CMD_Transfer) >> 8);
        cmd_low  = static_cast<uint8_t>(cmd_addr(CMD_Transfer) & 0xFF);
        dest_addr_high = static_cast<uint8_t>(address >> 8);
        dest_addr_low  = static_cast<uint8_t>(address & 0xFF);
        amount = len;
    }

};
ASSERT_Z80_PACKET_SIZE(5,TransferPacket);

// CopyPacket: Unified with CMD_Transfer, CMD_Copy
struct  __attribute__ ((packed)) CopyPacket {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t amount;
    uint8_t dest_addr_high;
    uint8_t dest_addr_low;

    CopyPacket(){
        cmd_high = static_cast<uint8_t>(cmd_addr(CMD_Copy) >> 8);
        cmd_low  = static_cast<uint8_t>(cmd_addr(CMD_Copy) & 0xFF);
    };

    CopyPacket(uint16_t address, uint8_t len) {
        cmd_high = static_cast<uint8_t>(cmd_addr(CMD_Copy) >> 8);
        cmd_low  = static_cast<uint8_t>(cmd_addr(CMD_Copy) & 0xFF);
        dest_addr_high = static_cast<uint8_t>(address >> 8);
        dest_addr_low  = static_cast<uint8_t>(address & 0xFF);
        amount = len;
    }

};
ASSERT_Z80_PACKET_SIZE(5,CopyPacket);

struct  __attribute__ ((packed))  FillPacket {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t amount_high;
    uint8_t amount_low;
    uint8_t start_addr_high;
    uint8_t start_addr_low;
    uint8_t fill_value;

    FillPacket(uint16_t address, uint16_t amount, uint8_t value) : 
                cmd_high(cmd_addr(CMD_Fill) >> 8), 
                cmd_low(cmd_addr(CMD_Fill) & 0xff),
                amount_high(static_cast<uint8_t>(amount >> 8)),
                amount_low(static_cast<uint8_t>(amount & 0xFF)),
                start_addr_high(static_cast<uint8_t>(address >> 8)),
                start_addr_low(static_cast<uint8_t>(address & 0xFF)),
                fill_value(value) {}
};
ASSERT_Z80_PACKET_SIZE(7,FillPacket);

// !!! fills backwards !!!
struct  __attribute__ ((packed)) Fill8Packet {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t addr_high;
    uint8_t addr_low;
    uint8_t amount;
    uint8_t fill_value;

    Fill8Packet() {
        cmd_high = cmd_addr(CMD_Fill8) >> 8;
        cmd_low = cmd_addr(CMD_Fill8) & 0xff;
    };
     // NOTE: Amount added to address because the Z80 routine fills backwards.
     // caller must add amount to the address
    Fill8Packet(uint16_t address, uint16_t amount, uint8_t value) : 
                cmd_high(cmd_addr(CMD_Fill8) >> 8), 
                cmd_low(cmd_addr(CMD_Fill8) & 0xff),
                addr_high(static_cast<uint8_t>((address) >> 8)),
                addr_low(static_cast<uint8_t>((address) & 0xFF)),
                amount(amount),
                fill_value(value) {}
};
ASSERT_Z80_PACKET_SIZE(6,Fill8Packet);

struct __attribute__ ((packed))  StackPacket {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t sp_addr_high;
    uint8_t sp_addr_low;

    StackPacket(uint16_t addr ) : 
        cmd_high(cmd_addr(CMD_Stack) >> 8), 
        cmd_low(cmd_addr(CMD_Stack) & 0xff) ,
        sp_addr_high(static_cast<uint8_t>(addr >> 8)), sp_addr_low(static_cast<uint8_t>(addr & 0xFF))  {}
};
ASSERT_Z80_PACKET_SIZE(4,StackPacket);

// copies a fixed amount of 32 bytes
struct  __attribute__ ((packed)) Copy32Packet {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t dest_addr_high;
    uint8_t dest_addr_low;

    Copy32Packet() : cmd_high(cmd_addr(CMD_Copy32) >> 8), 
                     cmd_low( cmd_addr(CMD_Copy32) & 0xff) {}
};
ASSERT_Z80_PACKET_SIZE(4,Copy32Packet);

struct __attribute__ ((packed))  WaitVBLPacket {
    uint8_t cmd_high;
    uint8_t cmd_low;
    
    WaitVBLPacket() : cmd_high(cmd_addr(CMD_VBL_Wait) >> 8), 
                      cmd_low(cmd_addr(CMD_VBL_Wait) & 0xff) {}
};
ASSERT_Z80_PACKET_SIZE(2,WaitVBLPacket);

struct  __attribute__ ((packed)) RequestSendDataPacket {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t amount_high;
    uint8_t amount_low;
    uint8_t start_addr_high;
    uint8_t start_addr_low;

    RequestSendDataPacket(uint16_t amount, uint16_t address) : 
        cmd_high(cmd_addr(CMD_SendData) >> 8), 
        cmd_low(cmd_addr(CMD_SendData) & 0xff), 
        amount_high(static_cast<uint8_t>(amount >> 8)), 
        amount_low(static_cast<uint8_t>(amount & 0xFF)),
        start_addr_high(static_cast<uint8_t>(address >> 8)), 
        start_addr_low(static_cast<uint8_t>(address & 0xFF))
        {}
};
ASSERT_Z80_PACKET_SIZE(6,RequestSendDataPacket);


// Allows Unified:-
//  CMD_Transfer
//  CMD_Copy
struct  __attribute__ ((packed)) MemoryPacket {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t amount;
    uint8_t dest_addr_high;
    uint8_t dest_addr_low;

    MemoryPacket(uint8_t cmd, uint16_t destAddr, uint8_t len) :
        cmd_high(cmd_addr(cmd) >> 8),
        cmd_low (cmd_addr(cmd) & 0xFF),
        amount (len),
        dest_addr_high (destAddr >> 8),
        dest_addr_low (destAddr & 0xFF)
    {}
};
ASSERT_Z80_PACKET_SIZE(5,MemoryPacket);


struct __attribute__ ((packed))  ClearAllRam {
    uint8_t cmd_high;
    uint8_t cmd_low;
    ClearAllRam() : cmd_high(cmd_addr(CMD_ClearAllRam) >> 8), 
                    cmd_low(cmd_addr(CMD_ClearAllRam) & 0xff) {}
};
ASSERT_Z80_PACKET_SIZE(2,ClearAllRam);



struct __attribute__ ((packed))  ClearScreenBitmap {
    uint8_t cmd_high;
    uint8_t cmd_low;
    ClearScreenBitmap() : cmd_high(cmd_addr(CMD_ClearScreenBitmap) >> 8), 
                          cmd_low(cmd_addr(CMD_ClearScreenBitmap) & 0xff) {}
};
ASSERT_Z80_PACKET_SIZE(2,ClearScreenBitmap);


struct __attribute__ ((packed))  ClearScreenAttributes {
    uint8_t cmd_high;
    uint8_t cmd_low;
    ClearScreenAttributes() : cmd_high(cmd_addr(CMD_ClearScreenAttributes) >> 8), 
                              cmd_low(cmd_addr(CMD_ClearScreenAttributes) & 0xff) {}
};
ASSERT_Z80_PACKET_SIZE(2,ClearScreenAttributes);


struct __attribute__ ((packed))  PlayClick {
    uint8_t cmd_high;
    uint8_t cmd_low;
    PlayClick() : cmd_high(cmd_addr(CMD_PlayClick) >> 8), 
                      cmd_low(cmd_addr(CMD_PlayClick) & 0xff) {}
};
ASSERT_Z80_PACKET_SIZE(2,PlayClick);


struct  __attribute__ ((packed))  Copy32x7WithFixedStride {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t start_addr_high;
    uint8_t start_addr_low;
    
    Copy32x7WithFixedStride(uint16_t address) : 
                cmd_high(cmd_addr(CMD_Copy32x7WithFixedStride) >> 8), 
                cmd_low(cmd_addr(CMD_Copy32x7WithFixedStride) & 0xff),
                start_addr_high(static_cast<uint8_t>(address >> 8)),
                start_addr_low(static_cast<uint8_t>(address & 0xFF))  {}
};
ASSERT_Z80_PACKET_SIZE(4,Copy32x7WithFixedStride);

// 128K paging register ($7FFD).
struct __attribute__ ((packed)) PageRam7FFD_Packet {
    uint8_t cmd_high;
    uint8_t cmd_low;
    uint8_t value;

    explicit PageRam7FFD_Packet(uint8_t value) :
        cmd_high(cmd_addr(CMD_PageRam7FFD) >> 8),
        cmd_low(cmd_addr(CMD_PageRam7FFD) & 0xFF),
        value(value) {}
};
ASSERT_Z80_PACKET_SIZE(3, PageRam7FFD_Packet);

// Test for a 128k Speccy - do we have $7FFD bank switching 
struct __attribute__ ((packed)) Detect128K_Packet {
    uint8_t cmd_high;
    uint8_t cmd_low;

    Detect128K_Packet() :
        cmd_high(cmd_addr(CMD_Detect128K) >> 8),
        cmd_low(cmd_addr(CMD_Detect128K) & 0xFF) {}
};
ASSERT_Z80_PACKET_SIZE(2, Detect128K_Packet);

#endif
