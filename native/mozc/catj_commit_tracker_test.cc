#include "catj_commit_tracker.h"

#include <cstdlib>
#include <iostream>
#include <string>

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
}  // namespace

int main() {
  TestReorderedConfirmations();
  TestLostAndStaleConfirmations();
  TestPendingLimit();
}
