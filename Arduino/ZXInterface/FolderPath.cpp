#include "FolderPath.h"

namespace FolderPath {
namespace detail {

uint16_t history[FOLDER_NAV_DEPTH];
uint8_t  depth = 0;

}  // namespace detail
}  // namespace FolderPath
