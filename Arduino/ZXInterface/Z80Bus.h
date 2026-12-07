#ifndef Z80BUS_H
#define Z80BUS_H

#include <stdint.h>

struct Z80Registers;
class FatFile;

namespace Z80Bus {

void setupPins();

extern void sendBytes8(uint8_t* data, uint8_t amount);
extern void sendByte(uint8_t* byte);
extern void sendBytes(uint8_t* byte,  uint16_t amount );

extern void sendSnaHeader(Z80Registers* regs);
extern void sendFillCommand(uint16_t address, uint16_t amount, uint8_t color);
extern void sendWaitVBLCommand();
extern void setStackCommand(uint16_t addr);
extern void pageRam7FFD(uint8_t value);
extern bool has128KBanking();

extern uint8_t getKeyboard();
extern uint8_t get_IO_Byte();

extern void rleOptimisedTransfer(uint8_t input_len, uint16_t addr, uint8_t* buf, uint8_t cmd);
extern void transferSnaData(FatFile* pFile, bool borderLoadingEffect = false, uint8_t skipIntialBytes=0);
extern bool transferSnaData(FatFile* pFile, uint16_t destination, uint32_t amount, bool borderLoadingEffect = false);
extern void executeSnapshot(Z80Registers* snaHeaderPacket);

extern void setSnaRom();
extern void setStockRom();

extern void waitHalt_syncWithZ80();
extern void triggerZ80NMI();
extern void hasZ80Resumed();

extern void SetBorderColour(uint8_t colour);

extern void beginBulkRead(uint16_t addr, uint16_t amount);
extern uint8_t bulkReadByte();
extern void endBulkRead();

}

#endif