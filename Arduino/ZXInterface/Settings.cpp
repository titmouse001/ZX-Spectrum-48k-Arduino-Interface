#include "Settings.h"

#include <Arduino.h>
#include <EEPROM.h>
#include <stddef.h>

#include "Constants.h"

namespace Settings {
namespace {

constexpr uint16_t EEPROM_MAGIC = 0x5A49;
constexpr uint8_t EEPROM_VERSION = 3;
constexpr int EEPROM_ADDRESS = 0;

struct __attribute__((packed)) StoredSettings {
  uint16_t magic;
  uint8_t version;
  struct __attribute__((packed)) {
    uint8_t uiSounds;
    uint8_t menuTheme;
    uint8_t slowMoDefault;
    uint8_t joystickMap[PHYSICAL_INPUT_COUNT];
  } values;
  uint8_t checksum;
};

static_assert(sizeof(StoredSettings) == 13, "EEPROM v3 record layout changed");

DeviceSettings current = {
  1, THEME_CLASSIC, 0,
  {OUTPUT_RIGHT, OUTPUT_LEFT, OUTPUT_DOWN, OUTPUT_UP,
   OUTPUT_FIRE1, (uint8_t)(OUTPUT_UP | OUTPUT_FIRE2)}
};

uint8_t checksumBytes(const uint8_t* bytes, uint8_t length) {
  uint8_t result = 0xA7;
  for (uint8_t i = 0; i < length; ++i) {
    result = (uint8_t)((result << 1) | (result >> 7));
    result ^= bytes[i];
  }
  return result;
}

bool valuesAreValid(const DeviceSettings& value) {
  if (value.uiSounds > 1 || value.menuTheme >= THEME_COUNT ||
      value.slowMoDefault > 3) {
    return false;
  }
  for (uint8_t i = 0; i < PHYSICAL_INPUT_COUNT; ++i) {
    if ((value.joystickMap[i] & (uint8_t)~OUTPUT_MASK) != 0) {
      return false;
    }
  }
  return true;
}

void setDefaultJoystickMap(DeviceSettings& value) {
  value.joystickMap[PHYSICAL_RIGHT] = OUTPUT_RIGHT;
  value.joystickMap[PHYSICAL_LEFT] = OUTPUT_LEFT;
  value.joystickMap[PHYSICAL_DOWN] = OUTPUT_DOWN;
  value.joystickMap[PHYSICAL_UP] = OUTPUT_UP;
  value.joystickMap[PHYSICAL_FIRE1] = OUTPUT_FIRE1;
  // Preserve the original interface behaviour: second fire also means Up.
  value.joystickMap[PHYSICAL_FIRE2] = OUTPUT_UP | OUTPUT_FIRE2;
}

void migrateFire2Action(uint8_t action, DeviceSettings& value) {
  setDefaultJoystickMap(value);
  switch (action) {
    case 1: // Previous FIRE2_UP_ONLY
      value.joystickMap[PHYSICAL_FIRE2] = OUTPUT_UP;
      break;
    case 2: // Previous FIRE2_FIRE2_ONLY
      value.joystickMap[PHYSICAL_FIRE2] = OUTPUT_FIRE2;
      break;
    case 3: // Previous FIRE2_FIRE1
      value.joystickMap[PHYSICAL_FIRE2] = OUTPUT_FIRE1;
      break;
    case 4: // Previous FIRE2_DISABLED
      value.joystickMap[PHYSICAL_FIRE2] = 0;
      break;
    case 0: // Previous FIRE2_UP_AND_FIRE2
    default:
      break;
  }
}

bool recordChecksumIsValid(const uint8_t* record, uint8_t checksumOffset,
                           uint8_t checksum) {
  return checksum == checksumBytes(record, checksumOffset);
}

}  // namespace

void resetDefaults() {
  current.uiSounds = 1;
  current.menuTheme = THEME_CLASSIC;
  current.slowMoDefault = 0;
  setDefaultJoystickMap(current);
}

void load() {
  uint16_t magic = 0;
  uint8_t version = 0;
  EEPROM.get(EEPROM_ADDRESS, magic);
  EEPROM.get(EEPROM_ADDRESS + (int)sizeof(magic), version);

  if (magic != EEPROM_MAGIC) {
    resetDefaults();
    return;
  }

  if (version == EEPROM_VERSION) {
    StoredSettings stored;
    EEPROM.get(EEPROM_ADDRESS, stored);
    if (recordChecksumIsValid(reinterpret_cast<const uint8_t*>(&stored),
                              (uint8_t)offsetof(StoredSettings, checksum),
                              stored.checksum)) {
      current.uiSounds = stored.values.uiSounds;
      current.menuTheme = stored.values.menuTheme;
      current.slowMoDefault = stored.values.slowMoDefault;
      for (uint8_t i = 0; i < PHYSICAL_INPUT_COUNT; ++i) {
        current.joystickMap[i] = stored.values.joystickMap[i];
      }
      if (valuesAreValid(current)) {
        return;
      }
    }
  }

  resetDefaults();
}

void save() {
  StoredSettings stored;
  stored.magic = EEPROM_MAGIC;
  stored.version = EEPROM_VERSION;
  stored.values.uiSounds = current.uiSounds;
  stored.values.menuTheme = current.menuTheme;
  stored.values.slowMoDefault = current.slowMoDefault;
  for (uint8_t i = 0; i < PHYSICAL_INPUT_COUNT; ++i) {
    stored.values.joystickMap[i] = current.joystickMap[i];
  }
  stored.checksum = checksumBytes(
      reinterpret_cast<const uint8_t*>(&stored),
      (uint8_t)offsetof(StoredSettings, checksum));
  EEPROM.put(EEPROM_ADDRESS, stored);  // EEPROM.put uses update semantics.
}

const DeviceSettings& get() {
  return current;
}

void set(const DeviceSettings& value) {
  if (valuesAreValid(value)) {
    current = value;
  }
}

uint8_t getJoystickMapping(uint8_t physicalInput) {
  if (physicalInput >= PHYSICAL_INPUT_COUNT) return 0;
  return current.joystickMap[physicalInput];
}

void setJoystickMapping(uint8_t physicalInput, uint8_t outputMask) {
  if (physicalInput >= PHYSICAL_INPUT_COUNT ||
      (outputMask & (uint8_t)~OUTPUT_MASK) != 0) {
    return;
  }
  current.joystickMap[physicalInput] = outputMask;
}

uint8_t mapJoystickOutput(uint8_t rawInput) {
  uint8_t mapped = 0;
  for (uint8_t physicalInput = 0; physicalInput < PHYSICAL_INPUT_COUNT;
       ++physicalInput) {
    if (rawInput & (uint8_t)(1U << physicalInput)) {
      mapped |= current.joystickMap[physicalInput];
    }
  }
  return mapped & INPUT_MASK;
}

uint8_t menuTextColour() {
  switch (current.menuTheme) {
    //case THEME_BLUE:    return COL::Attr(COL::BLACK, COL::BLUE, true);
    case THEME_GRAY:     return COL::Attr(COL::BLACK, COL::WHITE, true);
    case THEME_MAGENTA: return COL::Attr(COL::BLACK, COL::MAGENTA, true);
    case THEME_GREEN:   return COL::Attr(COL::BLACK, COL::GREEN, true);
    case THEME_CYAN:    return COL::Attr(COL::BLACK, COL::CYAN, true);
    case THEME_YELLOW:  return COL::Attr(COL::BLACK, COL::YELLOW, true);
    case THEME_WHITE:   return COL::BRIGHT_BLACK_WHITE;
    case THEME_OCEAN:   return COL::Attr(COL::BLACK, COL::CYAN, true);
    case THEME_FOREST:  return COL::Attr(COL::BLACK, COL::GREEN, true);
    case THEME_AMBER:   return COL::Attr(COL::BLACK, COL::YELLOW, true);
    case THEME_SUNSET:  return COL::Attr(COL::BLACK, COL::RED, true);
    case THEME_MONO:    return COL::BRIGHT_BLACK_WHITE;
    case THEME_INVERT:  return COL::Attr(COL::WHITE, COL::BLACK, true);
    case THEME_CLASSIC:
    default:            return COL::BRIGHT_BLACK_WHITE;
  }
}

uint8_t menuDirectoryColour() {
  switch (current.menuTheme) {
   // case THEME_BLUE:    return COL::Attr(COL::BLACK, COL::CYAN, true);
    case THEME_GRAY:     return COL::Attr(COL::BLACK, COL::YELLOW, false);
    case THEME_MAGENTA: return COL::Attr(COL::BLACK, COL::CYAN, true);
    case THEME_GREEN:   return COL::Attr(COL::BLACK, COL::YELLOW, true);
    case THEME_CYAN:    return COL::Attr(COL::BLACK, COL::WHITE, true);
    case THEME_YELLOW:  return COL::Attr(COL::BLACK, COL::WHITE, true);
    case THEME_WHITE:   return COL::BRIGHT_BLACK_CYAN;
    case THEME_OCEAN:   return COL::Attr(COL::BLACK, COL::WHITE, true);
    case THEME_FOREST:  return COL::Attr(COL::BLACK, COL::CYAN, true);
    case THEME_AMBER:   return COL::Attr(COL::BLACK, COL::MAGENTA, true);
    case THEME_SUNSET:  return COL::Attr(COL::BLACK, COL::YELLOW, true);
    case THEME_MONO:    return COL::Attr(COL::BLACK, COL::WHITE, false);
    case THEME_INVERT:  return COL::Attr(COL::CYAN, COL::BLACK, true);
    case THEME_CLASSIC:
    default:            return COL::BRIGHT_BLACK_CYAN;
  }
}

uint8_t menuHighlightColour() {
  switch (current.menuTheme) {
   // case THEME_BLUE:    return COL::Attr(COL::BLUE, COL::WHITE, true);
    case THEME_GRAY:     return COL::Attr(COL::WHITE, COL::BLACK, false);
    case THEME_MAGENTA: return COL::Attr(COL::MAGENTA, COL::WHITE, true);
    case THEME_GREEN:   return COL::Attr(COL::GREEN, COL::BLACK, true);
    case THEME_CYAN:    return COL::Attr(COL::CYAN, COL::BLACK, true);
    case THEME_YELLOW:  return COL::Attr(COL::YELLOW, COL::BLACK, true);
    case THEME_WHITE:   return COL::Attr(COL::WHITE, COL::BLACK, true);
    case THEME_OCEAN:   return COL::Attr(COL::BLUE, COL::WHITE, true);
    case THEME_FOREST:  return COL::Attr(COL::GREEN, COL::BLACK, true);
    case THEME_AMBER:   return COL::Attr(COL::YELLOW, COL::BLACK, true);
    case THEME_SUNSET:  return COL::Attr(COL::RED, COL::YELLOW, true);
    case THEME_MONO:    return COL::Attr(COL::WHITE, COL::BLACK, false);
    case THEME_INVERT:  return COL::Attr(COL::BLACK, COL::WHITE, true);
    case THEME_CLASSIC:
    default:            return COL::CYAN_BLACK;
  }
}

}  // namespace Settings
