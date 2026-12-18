#pragma once
#include <cstdint>

// Local flags for the standalone probe. No serialized Mozc attributes cross
// this boundary. The probe maps properties by name, never by Mozc bit number.
namespace mozc::converter {
enum Attribute : uint32_t {
  DEFAULT_ATTRIBUTE = 0,
  USER_DICTIONARY = 1,
  NO_MODIFICATION = 2,
  COMMAND_CANDIDATE = 4,
  SPELLING_CORRECTION = 8,
  TYPING_CORRECTION = 16,
  PARTIALLY_KEY_CONSUMED = 32,
  USER_HISTORY_PREDICTION = 64,
  BIGRAM = 128,
  UNIGRAM = 256,
};
}  // namespace mozc::converter
