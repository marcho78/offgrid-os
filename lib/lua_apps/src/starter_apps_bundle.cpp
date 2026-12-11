#include "lily/lua/starter_apps_bundle.hpp"

namespace lily::lua {

// Populated in Module 8 Task 4 with the 4 starter apps (signal_meter, calculator, morse_keyer, snake).
size_t starterAppCount() { return 0; }

const StarterAppAsset* starterAppAt(size_t index) {
  (void)index;
  return nullptr;
}

}  // namespace lily::lua
