#pragma once

#include <cstddef>

namespace lily::lua {

struct StarterAppAsset {
  const char* slug;
  const char* manifestJson;
  const char* mainLua;
};

size_t starterAppCount();
const StarterAppAsset* starterAppAt(size_t index);

}  // namespace lily::lua
