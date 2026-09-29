#pragma once
// Troll Bot — registers every prank with the brain. Add a line here for a new prank.
#include "core/brain.h"

namespace troll {

// Constructs all pranks (static storage) and adds them to the brain. Returns how many.
uint8_t registerAllPranks(Brain& brain);

}  // namespace troll
