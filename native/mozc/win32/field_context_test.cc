#include "field_context.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {
void Check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << message << '\n';
    std::exit(1);
  }
}
}  // namespace

int main() {
  using namespace std::chrono_literals;
  mozc::win32::CatjPrecedingReadWindow window;
  Check(window.limit() == 256, "initial TSF read");
  window.Record(36ms);
  Check(window.limit() == 256, "12 ms is the upper boundary");
  window.Record(15ms);
  Check(window.limit() == 64, "slow reads shorten the next range");
  window.Record(39ms);
  Check(window.limit() == 20, "second slow read reaches the minimum");
  window.Record(1ms);
  Check(window.limit() == 64, "recover one step at a time");
  window.Record(1ms);
  Check(window.limit() == 256, "fast reads restore the original range");

  mozc::win32::CatjCommittedText history;
  const int doc = 1, other_doc = 2, field = 3, other_field = 4;
  history.Append(&other_doc, &field, 0, 1, "字");
  Check(!history.clipped(), "confirmed field start");
  history.Append(&doc, &field, 2, 4, "川辺");
  Check(history.clipped(), "unobserved text before the first commit");
  history.Append(&doc, &field, 4, 6, "の橋");
  Check(history.At(&doc, &field, 6) == "川辺の橋", "consecutive confirmed surfaces in order");
  Check(history.At(&doc, &field, 5).empty(), "caret moved");
  Check(history.At(&other_doc, &field, 6).empty(), "different document");
  Check(history.At(&doc, &other_field, 6).empty(), "different field");
  history.Append(&doc, &field, 9, 10, "猫");
  Check(history.At(&doc, &field, 10) == "猫", "discontinuous commit starts a new suffix");
  history.Append(&doc, &field, 10, 777, std::string(767, 'x'));
  Check(history.At(&doc, &field, 777) == std::string(767, 'x') && history.clipped(),
        "fit 768 UTF-8 bytes without retaining part of a Japanese character");
  const long end = 777 + 1200 + 2;  // The final character is a UTF-16 pair.
  history.Append(&doc, &field, 777, end, std::string(1200, 'y') + "𠮷");
  Check(history.At(&doc, &field, end) == std::string(764, 'y') + "𠮷",
        "bounded suffix of a single long commit");
  history.Clear();
  Check(history.At(&doc, &field, end).empty() && !history.clipped(), "invalidation");
}
