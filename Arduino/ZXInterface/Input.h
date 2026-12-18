#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>

// Inputs come from the Spectrum keyboard & joystick. 
namespace Input {

enum class Command : uint8_t {
  None,
  Back,
  Advance,
  Confirm,
  PageUp,
  PageDown,
  OtherKey
};

Command read();  //joystick + keyboard 

inline void waitForRelease() {
  while (read() != Command::None) { }
}

inline void waitForAnyKey() {
  waitForRelease();
  while (read() == Command::None) { }
}

}

#endif