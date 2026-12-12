#ifndef FOLDER_PATH_H
#define FOLDER_PATH_H

#include <stdint.h>
#include "Constants.h"

// FolderPath: The file browser's current location.
//
// The browser is a stack of directory indices (each folder's position within its parent,
// excluding hidden entries), starting from the SD card's top-level folder.
//
// NOTE: An empty stack means "SD top-level folder" 
//       e.g. 0=first folder BELOW top-level folder

namespace FolderPath {

namespace detail {
extern uint16_t history[FOLDER_NAV_DEPTH];
extern uint8_t  depth;
}  // namespace detail

inline uint8_t  depth()       { return detail::depth; }
inline bool     inSubFolder() { return detail::depth > 0; }
inline bool     canEnter()    { return detail::depth < FOLDER_NAV_DEPTH; }
inline uint16_t indexAt(uint8_t level) { return detail::history[level]; }   // Folder index chosen at 'level'
inline void push(uint16_t folderIndex) { detail::history[detail::depth++] = folderIndex; } // Go one folder deeper.
inline uint16_t pop() { return detail::history[--detail::depth]; }          // Go up one folder 
inline void resetToRoot() { detail::depth = 0; }                            // Back to top-level folder

}  // namespace FolderPath

#endif
