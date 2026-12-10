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

  using mozc::win32::CatjAcpSpan;
  using mozc::win32::CatjRetypeTracker;
  CatjRetypeTracker retype;
  const auto begin = [&] {
    retype.Clear();
    retype.Commit(&doc, &field, {4, 7}, 12, 101);
    retype.Observe(true, 12, {7, 7}, CatjAcpSpan{4, 7}, std::nullopt);
  };
  const auto erase = [&](long position, long document_end) {
    retype.Observe(false, document_end, {position, position},
                   CatjAcpSpan{position, position}, std::nullopt);
  };
  const auto replace = [&] { return retype.Commit(&doc, &field, {4, 6}, 11, 102).commit_id; };

  begin();
  erase(6, 11);
  erase(4, 9);
  retype.Observe(true, 10, {5, 5}, CatjAcpSpan{4, 5}, CatjAcpSpan{4, 5});
  retype.Observe(true, 13, {8, 8}, CatjAcpSpan{5, 8}, CatjAcpSpan{4, 8});
  Check(replace() == 101, "a complete deletion survives intermediate preedit updates");
  begin();
  retype.Observe(false, 12, {4, 7}, std::nullopt, std::nullopt);
  retype.Observe(true, 10, {5, 5}, CatjAcpSpan{4, 5}, CatjAcpSpan{4, 5});
  Check(replace() == 101, "typing over a selected whole result");
  begin();
  Check(retype.Commit(&doc, &field, {7, 9}, 14, 103).commit_id == 0, "ordinary append");
  begin();
  erase(6, 11);
  Check(replace() == 0, "partial deletion is not a correction of the whole result");
  begin();
  erase(5, 10);
  retype.Observe(true, 13, {8, 8}, CatjAcpSpan{5, 8}, CatjAcpSpan{5, 8});
  const auto suffix = retype.Commit(&doc, &field, {5, 7}, 12, 102);
  Check(suffix.commit_id == 101 && suffix.offset_utf16 == 1, "retyped suffix offset");
  begin();
  retype.Observe(false, 12, {6, 7}, std::nullopt, std::nullopt);
  const auto selected_suffix = retype.Commit(&doc, &field, {6, 8}, 13, 102);
  Check(selected_suffix.commit_id == 101 && selected_suffix.offset_utf16 == 2,
        "typing directly over the selected suffix");
  begin();
  erase(5, 11);
  Check(retype.Commit(&doc, &field, {5, 7}, 12, 102).commit_id == 0,
        "an interior deletion does not remove the suffix");
  begin();
  erase(3, 9);
  Check(replace() == 0, "deleting across the anchor");
  begin();
  erase(5, 8);
  Check(replace() == 0, "a deletion extending into the following text cannot be linked");
  begin();
  erase(4, 9);
  retype.Observe(false, 9, {2, 2}, std::nullopt, std::nullopt);
  Check(replace() == 0, "moving away invalidates the deleted range");
  begin();
  erase(6, 11);
  retype.Observe(false, 11, {5, 5}, std::nullopt, std::nullopt);
  retype.Observe(false, 11, {6, 6}, std::nullopt, std::nullopt);
  Check(retype.Commit(&doc, &field, {6, 8}, 13, 102).commit_id == 0,
        "moving inside the kept prefix and back invalidates a deleted suffix");
  begin();
  erase(4, 9);
  retype.Observe(false, 10, {5, 5}, CatjAcpSpan{4, 5}, std::nullopt);
  Check(replace() == 0, "external pasted text invalidates the deletion");
  begin();
  erase(4, 9);
  retype.Observe(true, 10, {5, 5}, CatjAcpSpan{4, 5}, CatjAcpSpan{4, 5});
  retype.Observe(true, 9, {4, 4}, CatjAcpSpan{4, 4}, std::nullopt);
  Check(replace() == 0, "cancelled preedit cannot be paired with a later commit");
  begin();
  erase(4, 9);
  Check(retype.Commit(&other_doc, &field, {4, 6}, 11, 104).commit_id == 0,
        "distinct documents cannot be linked");
  begin();
  erase(4, 9);
  Check(retype.Commit(&doc, &other_field, {4, 6}, 11, 105).commit_id == 0,
        "distinct fields cannot be linked");
  begin();
  erase(4, 9);
  Check(retype.Commit(&doc, &field, {4, 6}, 11, 106).commit_id == 101,
        "a delayed edit still replaces the last commit in the same field");
}
