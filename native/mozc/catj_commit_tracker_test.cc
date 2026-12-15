#include "catj_commit_tracker.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {
using mozc::catj::CommitTracker;

void Require(bool ok, const char* description) {
  if (!ok) {
    std::cerr << description << '\n';
    std::exit(1);
  }
}

void TestReorderedConfirmations() {
  CommitTracker tracker;
  const auto first = tracker.Prepare(1, 42, "維持", {}, {{"いじ", "維持"}});
  const auto second = tracker.Prepare(1, 42, "意地", {{"いじ", "維持", "意地"}},
                                      {{"いじ", "意地"}});
  Require(!tracker.Confirm(second, 1, 41, "意地", false), "wrong focus");
  Require(!tracker.Confirm(second, 1, 42, "維持", false), "wrong text");
  Require(tracker.Confirm(second, 1, 42, "意地", true, first), "early ACK");
  Require(!tracker.Confirm(second, 1, 42, "意地", false), "duplicate ACK");
  Require(!tracker.TakeReady(), "wait for missing predecessor");
  Require(tracker.Confirm(first, 1, 42, "維持", false), "delayed ACK");
  const auto a = tracker.TakeReady();
  const auto b = tracker.TakeReady();
  Require(a && a->text == "維持" && !a->starts_new_run, "first commit");
  Require(b && b->text == "意地" && b->starts_new_run, "preserve run boundary");
  Require(b->corrections.size() == 1, "only explicit choice, no inferred retype");
  Require(!tracker.TakeReady(), "each confirmation recorded once");
}

void TestLostAndStaleConfirmations() {
  CommitTracker tracker;
  const auto lost = tracker.Prepare(1, 42, "甲", {}, {});
  const auto good = tracker.Prepare(1, 42, "乙", {}, {});
  const auto pending = tracker.Prepare(1, 42, "丙", {}, {});
  Require(tracker.Confirm(good, 1, 42, "乙", false), "confirmed after gap");
  const auto next = tracker.TakeReady(true);
  Require(next && next->text == "乙" && next->starts_new_run, "break at gap");
  Require(!tracker.Confirm(lost, 1, 42, "甲", false), "ignore skipped ACK");
  Require(!tracker.TakeReady(true), "do not invent an ACK");
  Require(tracker.Confirm(pending, 1, 42, "丙", false), "keep unconfirmed tail");
  tracker.Reset();
  Require(!tracker.TakeReady(true), "forget data on policy change");
  const auto stale = tracker.Prepare(1, 42, "丁", {}, {});
  Require(stale > pending, "do not reuse IDs after reset");
  Require(!tracker.Confirm(stale, 2, 42, "丁", false), "history was cleared");
  const auto fresh = tracker.Prepare(2, 42, "戊", {}, {});
  Require(tracker.Confirm(fresh, 2, 42, "戊", false) && tracker.TakeReady(),
          "old generation must not delay new records");
}

void TestPendingLimit() {
  CommitTracker tracker;
  const auto expired = tracker.Prepare(1, 42, "甲", {}, {});
  for (int i = 0; i < 8; ++i) tracker.Prepare(1, 42, "乙", {}, {});
  Require(!tracker.Confirm(expired, 1, 42, "甲", false), "bounded queue");
  Require(tracker.Confirm(expired + 1, 1, 42, "乙", false), "oldest retained");
  const auto ready = tracker.TakeReady();
  Require(ready && ready->starts_new_run, "separate runs after overflow");
}

void TestReuseAndRetype() {
  CommitTracker tracker;
  const auto send = [&](std::string text,
                        std::vector<mozc::catj::CommittedSegment> segments) {
    const auto id = tracker.Prepare(1, 42, text, {}, std::move(segments));
    Require(tracker.Confirm(id, 1, 42, text, false), "confirm");
    const auto ready = tracker.TakeReady();
    Require(ready && ready->text == text && ready->corrections.empty(),
            "commit text owned until delivery");
    return id;
  };
  send("日本語", {{"にほん", "日本"}, {"ご", "語"}});
  send("回答", {{"かいとう", "回答"}});
  const auto before = send("維持", {{"いじ", "維持"}});
  const auto after = tracker.Prepare(1, 42, "意地", {}, {{"いじ", "意地"}});
  auto copy = tracker;
  tracker.Reset();
  Require(!tracker.Confirm(after, 1, 42, "意地", false), "reset clears queue");
  Require(copy.Confirm(after, 1, 42, "意地", false, before),
          "copied tracker preserves predecessor");
  const auto ready = copy.TakeReady();
  Require(ready && ready->corrections.size() == 1 &&
              ready->corrections[0].rejected == "維持" &&
              ready->corrections[0].accepted == "意地",
          "reused segments preserve the right predecessor");
  send("猫", {});
}

void TestOwnsCommitBytes() {
  CommitTracker tracker;
  const std::string expected("a\0\xff", 3);
  for (const auto size : {0, 37, 38, 128}) {
    auto source = expected;
    const auto id = tracker.Prepare(1, 42, source, {},
                                    {{std::string(size, 'x'), source}});
    source.clear();
    Require(!tracker.Confirm(id, 1, 42, "a", false), "embedded NUL retained");
    Require(tracker.Confirm(id, 1, 42, expected, true), "exact byte match");
    const auto ready = tracker.TakeReady();
    Require(ready && ready->generation == 1 && ready->starts_new_run &&
                ready->text == expected && ready->corrections.empty(),
            "single segment preserves bytes at inline boundary");
  }
  const auto id = tracker.Prepare(1, 42, "日本語", {{"ご", "後", "語"}},
                                  {{"にほん", "日本"}, {"ご", "語"}});
  Require(tracker.Confirm(id, 1, 42, "日本語", false), "two segments");
  const auto ready = tracker.TakeReady();
  Require(ready && ready->text == "日本語" && ready->corrections.size() == 1 &&
              ready->corrections[0].accepted == "語",
          "stack views outlive the caller via Rust-owned copies");
  // The just-drained choice can now supply scratch buffers. Reuse them for
  // different fields while another acknowledgement is outstanding.
  const auto a = tracker.Prepare(1, 42, "雨",
      {{"あめ", "飴", "雨", "そと", "ふる", "あめ"}}, {{"あめ", "雨"}});
  const auto b = tracker.Prepare(1, 42, "紙",
      {{"かみ", "上", "紙"}}, {{"かみ", "紙"}});
  Require(tracker.Confirm(b, 1, 42, "紙", false) && !tracker.TakeReady() &&
              tracker.Confirm(a, 1, 42, "雨", false),
          "reused choice buffers preserve acknowledgement ordering");
  const auto first = tracker.TakeReady();
  const auto second = tracker.TakeReady();
  Require(first && second && first->corrections.size() == 1 &&
              second->corrections.size() == 1 &&
              first->corrections.front().preceding_reading == "そと" &&
              first->corrections.front().following_reading == "ふる" &&
              first->corrections.front().original_head == "あめ" &&
              second->corrections.front().accepted == "紙" &&
              second->corrections.front().original_head.empty(),
          "choice contents remain independent after recycling");
}
}  // namespace

int main() {
  TestReorderedConfirmations();
  TestLostAndStaleConfirmations();
  TestPendingLimit();
  TestReuseAndRetype();
  TestOwnsCommitBytes();
}
