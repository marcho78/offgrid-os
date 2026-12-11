#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include "lily/core/screen_stack.hpp"

namespace lily::core {

struct SearchEntry {
  ScreenId target = ScreenId::Home;
  const char* title = "";
  const char* keywords = "";
  const char* category = "";
};

struct SearchResult {
  const SearchEntry* entry = nullptr;
  uint8_t score = 0;  // Higher is better: 3=title prefix, 2=title substring, 1=keyword match
};

namespace detail {

inline char asciiLower(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool startsWithCI(const char* haystack, const char* needle) {
  if (haystack == nullptr || needle == nullptr) {
    return false;
  }
  while (*needle != '\0') {
    if (*haystack == '\0' || asciiLower(*haystack) != asciiLower(*needle)) {
      return false;
    }
    ++haystack;
    ++needle;
  }
  return true;
}

inline bool containsCI(const char* haystack, const char* needle) {
  if (haystack == nullptr || needle == nullptr) {
    return false;
  }
  if (*needle == '\0') {
    return true;
  }
  for (const char* p = haystack; *p != '\0'; ++p) {
    if (startsWithCI(p, needle)) {
      return true;
    }
  }
  return false;
}

}  // namespace detail

inline size_t searchCatalog(const SearchEntry* catalog,
                            size_t catalogLen,
                            const char* query,
                            SearchResult* out,
                            size_t outCapacity) {
  if (catalog == nullptr || out == nullptr || outCapacity == 0) {
    return 0;
  }

  const bool emptyQuery = (query == nullptr || query[0] == '\0');
  size_t count = 0;

  for (size_t i = 0; i < catalogLen; ++i) {
    uint8_t score = 0;
    if (emptyQuery) {
      score = 1;
    } else if (detail::startsWithCI(catalog[i].title, query)) {
      score = 3;
    } else if (detail::containsCI(catalog[i].title, query)) {
      score = 2;
    } else if (detail::containsCI(catalog[i].keywords, query)) {
      score = 1;
    }

    if (score == 0) {
      continue;
    }

    if (count < outCapacity) {
      out[count++] = SearchResult{&catalog[i], score};
    } else {
      // Replace lowest-scoring item if the new match ranks strictly higher
      size_t minIdx = 0;
      for (size_t j = 1; j < count; ++j) {
        if (out[j].score < out[minIdx].score) {
          minIdx = j;
        }
      }
      if (score > out[minIdx].score) {
        out[minIdx] = SearchResult{&catalog[i], score};
      }
    }
  }

  // Stable insertion sort descending by score (preserves catalog order on ties)
  for (size_t i = 1; i < count; ++i) {
    const SearchResult key = out[i];
    size_t j = i;
    while (j > 0 && out[j - 1].score < key.score) {
      out[j] = out[j - 1];
      --j;
    }
    out[j] = key;
  }

  return count;
}

}  // namespace lily::core
