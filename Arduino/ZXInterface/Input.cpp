#include "Input.h"
#include "Utils.h"
#include "Z80Bus.h"

// Reads both the joystick and the Spectrum keyboard and translates them into
// a common logical input command.
Input::Command Input::read() {
  const uint8_t joy = Utils::readJoystick();
  // bits "XsfFUDLR"
  if (joy & (0x10 | 0x40)) return Command::Confirm;
  if (joy & 0x01) return Command::PageDown;    // Joy left
  if (joy & 0x02) return Command::PageUp;      // Joy Right
  if (joy & 0x04) return Command::Advance;     // Joy Down
  if (joy & 0x08) return Command::Back;        // Joy UP

  switch (Z80Bus::getKeyboard()) {
    case 'Q': return Command::Back;
    case 'A': return Command::Advance;
    case 'O': return Command::PageUp;
    case 'P': return Command::PageDown;
    case 0x0D: return Command::Confirm;   // 0x0D=enter
    case  0 : return Command::None;
    default: return Command::OtherKey;
  }
}