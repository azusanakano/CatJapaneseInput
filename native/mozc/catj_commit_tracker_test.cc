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

void TestEfficiency() {
  mozc::catj::EfficiencyTracker tracker;
  using Event = mozc::catj::EfficiencyEvent;
  tracker.Offer(1, "神", true);
  tracker.Observe(Event{.epoch = 1, .key = true, .composing = true,
                        .suggestions = {"紙", "神", "髪"}});
  tracker.Observe(Event{.epoch = 1, .key = true, .conversion = "紙"});
  tracker.Observe(Event{.epoch = 1, .key = true, .conversion = "神"});
  auto sample = tracker.Observe(Event{.epoch = 1, .key = true, .result = "神"});
  Require(sample.keys == 4 && sample.characters == 1 && sample.converted &&
              !sample.initial && sample.offered && !sample.top1 && sample.top3 &&
              sample.word && sample.pair,
          "compare with first conversion and pre-conversion suggestions");
  tracker.Observe(Event{.epoch = 1, .key = true, .composing = true,
                        .suggestions = {"日本語"}});
  sample = tracker.Observe(Event{.epoch = 1, .result = "日本語"});
  Require(sample.characters == 3 && sample.keys == 1 && !sample.converted &&
              sample.top1 && sample.top3, "mouse submission counts no extra key");
  tracker.Observe(Event{.epoch = 1, .key = true, .composing = true,
                        .suggestions = {"猫"}});
  tracker.Observe(Event{.epoch = 1, .key = true, .composing = true});
  sample = tracker.Observe(Event{.epoch = 1, .key = true, .result = "猫"});
  Require(!sample.offered, "do not reuse suggestions from an older preedit");
  tracker.Observe(Event{.epoch = 1, .key = true, .conversion = "猫"});
  tracker.Observe(Event{.epoch = 1, .key = true});
  sample = tracker.Observe(Event{.epoch = 1, .key = true, .result = "ねこ"});
  Require(!sample.converted && sample.keys == 1, "cancel resets key count");
  tracker.Observe(Event{.epoch = 1, .key = true, .conversion = "猫"});
  tracker.Observe(Event{.epoch = 1, .key = true, .composing = true});
  sample = tracker.Observe(Event{.epoch = 1, .key = true, .result = "ねこ"});
  Require(!sample.converted && sample.keys == 3,
          "return to reading discards the cancelled candidate but keeps keys");
  tracker.Observe(Event{.epoch = 1, .key = true, .conversion = "猫"});
  tracker.Observe(Event{.epoch = 1, .key = true, .composing = true});
  tracker.Observe(Event{.epoch = 1, .key = true, .conversion = "猫舌"});
  sample = tracker.Observe(Event{.epoch = 1, .key = true, .result = "猫舌"});
  Require(sample.initial && sample.converted, "a new conversion has its own first choice");
  tracker.Observe(Event{.epoch = 1, .key = true, .conversion = "猫"});
  sample = tracker.Observe(Event{.epoch = 1, .key = true, .composing = true,
                                 .suggestions = {"犬"}, .result = "猫"});
  Require(sample.initial && sample.keys == 1, "auto commit excludes the next letter");
  sample = tracker.Observe(Event{.epoch = 1, .key = true, .result = "犬"});
  Require(sample.top1 && sample.keys == 2, "the new preedit owns its first key");
  tracker.Observe(Event{.epoch = 1, .key = true, .conversion = "猫"});
  sample = tracker.Observe(Event{.epoch = 3, .key = true, .result = "猫"});
  Require(!sample.converted && sample.keys == 1, "reset invalidates pending data");
  Require(!tracker.Observe(Event{.key = true, .result = "猫"}).epoch,
          "no sample when disabled");
  tracker.Observe(Event{.epoch = 3, .revision = 2, .key = true, .composing = true,
                        .suggestions = {"犬"}});
  sample = tracker.Observe(Event{.epoch = 3, .revision = 3, .key = true,
                                 .result = "犬🐕"});
  Require(!sample.offered && sample.characters == 2 && sample.keys == 1,
          "focus changes do not mix fields, supplementary characters count once");
}

void TestReorderedConfirmations() {
  CommitTracker tracker;
  const auto first = tracker.Prepare(1, 42, "維持", {}, {{"いじ", "維持"}});
  tracker.SetEfficiency(first, {.epoch = 1, .keys = 4});
  const auto second = tracker.Prepare(1, 42, "意地", {{"いじ", "維持", "意地"}},
                                      {{"いじ", "意地"}});
  Require(!tracker.Confirm(second, 1, 41, "意地", false), "wrong focus");
  Require(!tracker.Confirm(second, 1, 42, "維持", false), "wrong text");
  Require(tracker.Confirm(second, 1, 42, "意地", true, first), "early ACK");
  Require(!tracker.Confirm(second, 1, 42, "意地", false), "duplicate ACK");
  Require(!tracker.TakeReady(), "wait for missing predecessor");
  Require(tracker.Confirm(first, 1, 42, "維持", false), "delayed ACK");
  const auto a = tracker.TakeReady();
  Require(tracker.LastWord(1, 42).empty(), "pending later edit");
  Require(tracker.LastSegments().size() == 1 &&
              tracker.LastSegments()[0].reading == "いじ", "ordered word reading");
  const auto b = tracker.TakeReady();
  Require(a && a->text == "維持" && !a->starts_new_run, "first commit");
  Require(b && b->text == "意地" && b->starts_new_run, "preserve run boundary");
  Require(a->efficiency.keys == 4 && !b->efficiency.epoch,
          "efficiency data follows only its confirmed commit ID");
  Require(b->corrections.size() == 1, "only explicit choice, no inferred retype");
  Require(b->previous_word.empty(), "no link across replacement");
  Require(tracker.LastWord(1, 42) == "意地", "use current confirmed word");
  Require(tracker.LastWord(2, 42).empty() && tracker.LastWord(1, 43).empty(),
          "never carry a word across a clear or focus change");
  tracker.BreakWordRun();
  Require(tracker.LastWord(1, 42).empty(), "no link across reset");
  Require(!tracker.TakeReady(), "each confirmation recorded once");
}

void TestDocumentRevision() {
  CommitTracker tracker;
  const auto a = tracker.Prepare(1, 42, "維持", {}, {{"いじ", "維持"}}, 7);
  const std::vector<mozc::catj::CommittedSegment> parts = {{"かみ", "紙"}};
  const auto b = tracker.Prepare(1, 42, "紙", {}, parts, 8);
  Require(tracker.Confirm(b, 1, 42, "紙", false) &&
              tracker.Confirm(a, 1, 42, "維持", false), "reordered across edit");
  Require(tracker.TakeReady().has_value(), "deliver old commit");
  const auto next = tracker.TakeReady();
  Require(next && next->previous_word.empty(), "never learn across external edit");
  Require(tracker.LastWord(1, 42, 8) == "紙" &&
              tracker.LastWord(1, 42, 9).empty(), "only the issuing document");
  const auto c = tracker.Prepare(1, 42, "神", {}, {{"かみ", "神"}}, 9);
  Require(tracker.Confirm(c, 1, 42, "神", true, b), "confirm retyping");
  const auto retyped = tracker.TakeReady();
  Require(retyped && retyped->corrections.size() == 1 &&
              retyped->corrections.front().rejected == "紙" &&
              tracker.LastWord(1, 42, 9) == "神", "retyping survives an edit");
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
          "the session owns copies after the caller's views expire");
  Require(tracker.LastWord(1, 42) == "語", "use only the last confirmed segment");
  // Submit different fields while another acknowledgement is outstanding.
  const auto a = tracker.Prepare(1, 42, "雨",
      {{"あめ", "飴", "雨", "そと", "ふる", "あめ"}}, {{"あめ", "雨"}});
  const auto b = tracker.Prepare(1, 42, "紙",
      {{"かみ", "上", "紙"}}, {{"かみ", "紙"}});
  Require(tracker.Confirm(b, 1, 42, "紙", false) && !tracker.TakeReady() &&
              tracker.Confirm(a, 1, 42, "雨", false),
          "explicit choices preserve acknowledgement ordering");
  const auto first = tracker.TakeReady();
  const auto second = tracker.TakeReady();
  Require(first && second && first->previous_word == "語" &&
              second->previous_word == "雨", "link confirmed words in input order");
  Require(first && second && first->corrections.size() == 1 &&
              second->corrections.size() == 1 &&
              first->corrections.front().preceding_reading == "そと" &&
              first->corrections.front().following_reading == "ふる" &&
              first->corrections.front().original_head == "あめ" &&
              second->corrections.front().accepted == "紙" &&
              second->corrections.front().original_head.empty(),
          "choice contents remain independent after delivery");
}

void TestChoiceOwnershipAndRetype() {
  CommitTracker tracker;
  const auto before = tracker.Prepare(1, 42, "白い神", {},
      {{"しろい", "白い"}, {"かみ", "神"}});
  Require(tracker.Confirm(before, 1, 42, "白い神", false) && tracker.TakeReady(),
          "prepare a two-segment predecessor");
  std::vector<mozc::catj::Correction> choices = {
      {"かみ", "上", "紙", "しろい", "", "髪"}};
  const auto* original = choices.data();
  std::vector<mozc::catj::CommittedSegment> parts = {{"しろい", "白い"}, {"かみ", "紙"}};
  const auto id = tracker.Prepare(1, 42, "白い紙", std::move(choices), parts);
  parts.clear();
  auto copy = tracker;
  Require(tracker.Confirm(id, 1, 42, "白い紙", false), "accept explicit choice");
  auto ready = tracker.TakeReady();
  Require(ready && ready->corrections.size() == 1 &&
              ready->corrections.data() == original,
          "explicit correction storage moves through the queue");
  ready->corrections[0].original_head.clear();
  Require(copy.Confirm(id, 1, 42, "白い紙", false, before),
          "copy owns its predecessor and moved choices");
  auto both = copy.TakeReady();
  Require(both && both->corrections.size() == 2 &&
              both->corrections[0].original_head == "髪" &&
              both->corrections[1].rejected == "神" &&
              both->corrections[1].accepted == "紙",
          "explicit choices precede a verified retype");
}
void TestOwnedCommits() {
  using mozc::catj::CommittedSegment;
  using mozc::catj::Correction;
  CommitTracker tracker;
  auto send = [&](const std::string& text, const std::string& ending) {
    std::vector<CommittedSegment> segments = {
        {"しろい", "白い"}, {"おおきな", "大きな"}, {"かみ", ending}};
    return tracker.Prepare(1, 42, text, {{"かみ", "髪", ending}}, std::move(segments));
  };
  std::string source = "白い大きな神";
  const auto first = send(source, "神");
  source.clear();
  Require(tracker.Confirm(first, 1, 42, "白い大きな神", false) && tracker.TakeReady(),
          "a borrowed string is owned after Prepare");
  const auto second = send("白い大きな紙", "紙");
  const auto third = send("白い大きな髪", "髪");
  CommitTracker copy = tracker;
  CommitTracker moved(std::move(tracker));
  tracker = std::move(moved);
  for (auto* queue : {&tracker, &copy}) {
    Require(!queue->Confirm(second, 1, 42, "白い大きな髪", false) &&
                queue->Confirm(third, 1, 42, "白い大きな髪", false) &&
                !queue->TakeReady() &&
                queue->Confirm(second, 1, 42, "白い大きな紙", false, first),
            "moves and copies retain overlapping owned commits and predecessor");
    const auto a = queue->TakeReady();
    const auto b = queue->TakeReady();
    Require(a && a->text == "白い大きな紙" && a->corrections.size() == 2 &&
                a->corrections[0].rejected == "髪" && a->corrections[1].rejected == "神" &&
                a->corrections[1].accepted == "紙" &&
                b && b->text == "白い大きな髪" && b->corrections.size() == 1,
            "deferred three-segment retype follows the explicit choice");
  }
  const auto stale = send("白い大きな紙", "紙");
  for (int i = 0; i < 8; ++i) send("白い大きな神", "神");
  Require(!tracker.Confirm(stale, 1, 42, "白い大きな紙", false), "owned queue overflow");
  tracker.Reset();
  const std::string binary("0123456789abcdefgh\0xyz", 22);
  auto bytes = binary;
  std::vector<CommittedSegment> parts = {{"a", "different"}, {"b", "surface"}};
  const auto id = tracker.Prepare(1, 42, std::move(bytes), {}, std::move(parts));
  Require(tracker.Confirm(id, 1, 42, binary, true), "owned text can differ from segments");
  const auto ready = tracker.TakeReady();
  Require(ready && ready->text == binary && ready->starts_new_run && ready->corrections.empty(),
          "owned storage works after reset, including NUL and no explicit correction");
}

void TestWrappedSlotsAndGaps() {
  CommitTracker queue;
  const std::vector<mozc::catj::CommittedSegment> parts = {
      {"しろい", "白い"}, {"かみ", "紙"}};
  for (int round = 0; round < 3; ++round) {
    uint64_t last = 0;
    for (int i = 0; i < 8; ++i) {
      last = queue.Prepare(1, 42, "白い紙",
                           {{"かみ", std::to_string(i), "紙"}}, parts);
    }
    Require(!queue.Confirm(last - 8, 1, 42, "白い紙", false), "late ACK");
    Require(queue.Confirm(last, 1, 42, "白い紙", false), "last of eight");
    auto copy = queue;
    const auto ready = queue.TakeReady(true);
    Require(ready && ready->starts_new_run && ready->corrections.size() == 1 &&
                ready->corrections[0].rejected == "7" && !queue.TakeReady(),
            "skip a full prefix across slot zero");
    Require(copy.Confirm(last - 7, 1, 42, "白い紙", false), "independent copy");
    const auto first = copy.TakeReady();
    Require(first && !first->starts_new_run && first->corrections.size() == 1 &&
                first->corrections[0].rejected == "0", "first slot intact");
  }
}
}  // namespace

int main() {
  TestEfficiency();
  TestReorderedConfirmations();
  TestDocumentRevision();
  TestLostAndStaleConfirmations();
  TestPendingLimit();
  TestReuseAndRetype();
  TestOwnsCommitBytes();
  TestChoiceOwnershipAndRetype();
  TestOwnedCommits();
  TestWrappedSlotsAndGaps();
}
