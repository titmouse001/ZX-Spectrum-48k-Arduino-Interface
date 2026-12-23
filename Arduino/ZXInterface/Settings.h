#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>

namespace Settings {

// DB9 physical inputs are converted into Kempston outputs. Each physical
// input can drive any combination of Kempston outputs (or be disabled).
enum PhysicalInput : uint8_t {
  PHYSICAL_RIGHT = 0,
  PHYSICAL_LEFT,
  PHYSICAL_DOWN,
  PHYSICAL_UP,
  PHYSICAL_FIRE1,
  PHYSICAL_FIRE2,
  PHYSICAL_INPUT_COUNT
};

enum JoystickOutput : uint8_t {
  OUTPUT_RIGHT = 0x01,
  OUTPUT_LEFT  = 0x02,
  OUTPUT_DOWN  = 0x04,
  OUTPUT_UP    = 0x08,
  OUTPUT_FIRE1 = 0x10,
  OUTPUT_FIRE2 = 0x20,
  OUTPUT_MASK  = 0x3F
};

enum MenuTheme : uint8_t {
  THEME_CLASSIC = 0,
//THEME_BLUE,
  THEME_GRAY,
  THEME_MAGENTA,
  THEME_GREEN,
  THEME_CYAN,
  THEME_YELLOW,
  THEME_WHITE,
  THEME_OCEAN,
  THEME_FOREST,
  THEME_AMBER,
  THEME_SUNSET,
  THEME_MONO,
  THEME_INVERT,
  THEME_COUNT
};

struct DeviceSettings {
  uint8_t uiSounds;
  uint8_t menuTheme;
  uint8_t slowMoDefault;
  // Index follows PhysicalInput. Each byte is a bitmask of JoystickOutput.
  uint8_t joystickMap[PHYSICAL_INPUT_COUNT];
};

void load();
void save();
void resetDefaults();
const DeviceSettings& get();
void set(const DeviceSettings& value);

uint8_t mapJoystickOutput(uint8_t rawInput);
uint8_t getJoystickMapping(uint8_t physicalInput);
void setJoystickMapping(uint8_t physicalInput, uint8_t outputMask);

uint8_t menuTextColour();
uint8_t menuDirectoryColour();
uint8_t menuHighlightColour();

}  // namespace Settings

#endif
