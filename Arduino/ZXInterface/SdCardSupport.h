#ifndef SDCARD_SUPPORT_H
#define SDCARD_SUPPORT_H

#include <stdint.h>
#include "src/fatlib/SdFat.h"


// "SdFatConfig.h" options, I'm using "USE_LONG_FILE_NAMES 1"
// Leaving SdFatConfig.h as default will do this already, see note at EOF to free up some flash memory.

class SdCardSupport {

private:
static SdFat32 sd;
static FatFile root;   // The FILE BROWSER's current folder, NOT always "SD:/" (see syncRootToDepth())
static FatFile file;   // Shared working file

static void reopenRoot();   // root="SD:/"

public:

static bool init(); //uint8_t csPin) ;

static void syncRootToDepth();

static SdFat32& getSd() { return sd; }
static FatFile& getRoot() { return root; }
static FatFile& getFile() { return file; }
static FatFile& closeFile();

static bool isInserted();
static bool copyScratchTo(FatFile& dir, const char* toFileName);
static bool findFreeFilename(FatFile& dir,  char* filename);

static uint16_t countSnapshotFiles();
static FatFile* openFileByIndex(uint16_t searchIndex);

// Files/folders in "SD:/" (scratch file, SHOTS, save folders) are opened by name using SdFat's
// working directory, which is "SD:/" and is never changed. They do not use 'root' or 'file',
// so the browser's current folder is left alone and call order doesn't matter.
static bool openOrCreateDirectory(FatFile& dir, const char* folderName);  // in "SD:/"; dir must be closed

};

#endif

