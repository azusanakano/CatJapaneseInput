#pragma once
#include <cstddef>
#include <cstdint>

// Only the private benchmark build includes this file. No clock reads, locks,
// dynamic allocation, copies of user text or console output in these hooks.
namespace catj_bench {
struct Trace {
  int snapshots = 0;
  std::size_t bytes = 0;
  int entries = 0;
  bool prediction = false;
  bool normal = false;
  std::size_t segments = 0;
  std::size_t candidates = 0;
  bool model = false;
  bool busy = false;
  bool has_text = false;
  std::size_t used_bytes = 0;
  std::int64_t budget_us = 0;
  bool prepared = false;
  bool compared = false;
  bool promoted = false;
  bool expired = false;
  bool nonfinite = false;
};
inline thread_local Trace event{};
}  // namespace catj_bench
