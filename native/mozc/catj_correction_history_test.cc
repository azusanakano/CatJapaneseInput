#include "catj_correction_history.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>

namespace {

using mozc::catj::Correction;
using mozc::catj::CorrectionHistory;
using mozc::catj::CorrectionContext;
using mozc::catj::CorrectionMatch;
using mozc::catj::CommittedSegment;
using mozc::catj::FindRetypedCorrection;
using mozc::catj::MatchesCorrection;

void Require(bool ok, const char* description) {
  if (!ok) {
    std::cerr << description << '\n';
    std::exit(1);
  }
}

std::string RepeatKana(const char* kana, std::size_t count) {
  std::string result;
  for (std::size_t i = 0; i < count; ++i) result.append(kana);
  return result;
}

void TestMatching() {
  CorrectionHistory history;
  history.Record({"ｲｼﾞﾃﾞﾓ", "維持でも", "意地でも", "ヒンイヲ", "タモツ"});
  const auto entries = history.entries();
  Require(entries.size() == 1 && entries[0].reading == "いじでも",
          "store the normalized reading of an explicit correction");
  const auto& correction = entries[0];
  const auto exact = CorrectionContext::Create("ｲｼﾞﾃﾞﾓ", "ひんいを", "タモツ");
  Require(exact && exact->Match(correction) == CorrectionMatch::kExact,
          "recall a repeated correction after reading normalization");
  auto copied = *exact;
  const auto moved = std::move(copied);
  Correction extended = correction;
  extended.preceding_reading = "前のひんいを";
  extended.following_reading = "ちがう";
  Require(moved.Match(extended) == CorrectionMatch::kSimilar,
          "a copied query retains its four-kana left edge");
  extended.preceding_reading = "前のふんいを";
  Require(moved.Match(extended) == CorrectionMatch::kNone,
          "three left kana do not override conflicting right context");
  extended.preceding_reading = std::string(1, static_cast<char>(0xff)) + "ひんいを";
  Require(moved.Match(extended) == CorrectionMatch::kNone,
          "reject malformed saved text even when the edge matches");
  Require(MatchesCorrection(correction, "イジデモ", "そのひんいを", ""),
          "recall a correction with a shared preceding suffix");
  Require(MatchesCorrection(correction, "いじでも", "", "たもつため"),
          "recall a correction with a shared following prefix");
  Require(MatchesCorrection(correction, "いじでも", "そのひんいを", "たもつため"),
          "reuse matching edges when both neighbors are extended");
  Require(MatchesCorrection(correction, "いじでも", "そのひんいを", "まもる") &&
              !MatchesCorrection(correction, "いじでも", "ふんいを", "まもる") &&
              MatchesCorrection(correction, "いじでも", "ふんいを", "") &&
              !MatchesCorrection(correction, "いじでも", "りそうを", "たもつため"),
          "distinguish absent and conflicting neighbors at the kana threshold");
  Require(!MatchesCorrection(correction, "いじでも", "ひんい", "まもる") &&
              !MatchesCorrection(correction, "いじでも", "かいしゃを", "ふやす"),
          "do not reuse an interior match or a particle by itself");
  Require(!MatchesCorrection(correction, "いじ", "ひんいを", "たもつ") &&
              !MatchesCorrection(correction, "いじでもいい", "ひんいを", "たもつ") &&
              !MatchesCorrection(correction, "いじでも", "", ""),
          "do not reuse a prefix or carry contextual evidence into bare input");

  history.Clear();
  history.Record({"かなえ", "香苗", "佳苗", "", ""});
  Require(MatchesCorrection(history.entries()[0], "かなえ", "", "") &&
              !MatchesCorrection(history.entries()[0], "かなえ", "ゆめを", "る") &&
              !MatchesCorrection(history.entries()[0], "かなえる", "", ""),
          "a bare name correction does not affect an unrelated phrase or verb");

  history.Clear();
  history.Record({"よむ", "読む", "詠む", "うたを", ""});
  Require(MatchesCorrection(history.entries()[0], "よむ", "わかうたを", "") &&
              !MatchesCorrection(history.entries()[0], "よむ", "ほんを", ""),
          "same-reading homophones still need a matching context");

  history.Clear();
  history.Record({"よむ", "読む", "詠む", "しを", ""});
  Require(MatchesCorrection(history.entries()[0], "よむ", "シヲ", "") &&
              !MatchesCorrection(history.entries()[0], "よむ", "げんだいしを", "") &&
              !MatchesCorrection(history.entries()[0], "よむ", "しを", "とき"),
          "exact repeats can use short anchors without extending them to new contexts");

  history.Clear();
  history.Record({"いじでも", "維持でも", "意地でも",
                  RepeatKana("あ", 40) + "ひんいを",
                  "たもつ" + RepeatKana("あ", 40)});
  const auto& bounded = history.entries()[0];
  Require(bounded.preceding_reading.size() == CorrectionHistory::kMaxAnchorBytes &&
              bounded.following_reading.size() == CorrectionHistory::kMaxAnchorBytes &&
              MatchesCorrection(bounded, "いじでも", "ひんいを", "") &&
              MatchesCorrection(bounded, "いじでも", "", "たもつ"),
          "bound both sides without cutting off the part next to the correction");
}

void TestRetypedCorrection() {
  const std::vector<CommittedSegment> original = {
      {"しつもんに", "質問に"}, {"かいとう", "回答"}, {"した", "した"}};
  auto revised = original;
  revised[1] = {"カイトウ", "解凍"};
  auto correction = FindRetypedCorrection(original, revised, 0);
  Require(correction && correction->reading == "かいとう" &&
              correction->rejected == "回答" && correction->accepted == "解凍" &&
              correction->preceding_reading == "しつもんに" &&
              correction->following_reading == "した",
          "a single changed segment keeps the original neighboring readings");
  const std::vector<CommittedSegment> phrase = {
      {"えもじ", "🐈"}, {"かいとう", "回答"}};
  const std::vector<CommittedSegment> suffix = {{"かいとう", "解凍"}};
  correction = FindRetypedCorrection(phrase, suffix, 2);
  Require(correction && correction->preceding_reading == "えもじ" &&
              correction->following_reading.empty(), "align a suffix by UTF-16 units");
  Require(!FindRetypedCorrection(phrase, suffix, 1) &&
              !FindRetypedCorrection(phrase, suffix, 3),
          "ignore an edit starting within a character or segment");
  revised[0].value = "質問二";
  Require(!FindRetypedCorrection(original, revised, 0),
          "ignore ambiguous edits affecting multiple segments");
  revised = original;
  revised[1] = {"こたえ", "答え"};
  Require(!FindRetypedCorrection(original, revised, 0) &&
              !FindRetypedCorrection(original, original, 0),
          "ignore a different reading or an unchanged surface");
}

void TestReplacementAndBounds() {
  CorrectionHistory history;
  history.Record({"かなえ", "香苗", "佳苗", "", ""});
  history.Record({"かなえ", "香苗", "叶絵", "しんゆうの", ""});
  history.Record({"カナエ", "佳苗", "香苗", "", ""});
  Require(history.entries().size() == 2 &&
              history.entries().front().accepted == "叶絵" &&
              history.entries().back().accepted == "香苗",
          "replacing a contextual key puts the newest explicit choice last");

  history.Clear();
  for (std::size_t i = 0; i <= CorrectionHistory::kMaxEntries; ++i) {
    history.Record({std::to_string(i), "前", "後", "", ""});
  }
  Require(history.entries().size() == CorrectionHistory::kMaxEntries &&
              history.entries().front().reading == "1" &&
              history.entries().back().reading ==
                  std::to_string(CorrectionHistory::kMaxEntries),
          "evict the oldest key when the correction store reaches its limit");
  history.Clear();
  Require(history.empty(), "clear all of the correction history");
}

void TestChainedCorrections() {
  CorrectionHistory history;
  history.Record({"はし", "橋", "箸", "", ""});
  history.Record({"ハシ", "箸", "端", "", "", "橋"});
  Require(history.entries().size() == 1 &&
              history.entries().front().rejected == "橋" &&
              history.entries().front().accepted == "端" &&
              history.entries().front().original_head.empty(),
          "retain only the original head and the latest choice");
  CorrectionHistory expected;
  expected.Record({"はし", "橋", "端", "", ""});
  Require(history.Serialize() == expected.Serialize(),
          "chaining requires no change to the CATJC1 format");
  history.Record({"はし", "端", "端", "", "", "橋"});
  Require(history.Serialize() == expected.Serialize(),
          "confirming the displayed head is not another correction");
  history.Record({"はし", "端", "橋", "", "", "橋"});
  Require(history.entries().front().rejected == "端" &&
              history.entries().front().accepted == "橋",
          "reverting records the reverse preference");
}

void TestSerialization() {
  CorrectionHistory history;
  auto restored = CorrectionHistory::Deserialize(history.Serialize());
  Require(restored && restored->empty(), "round-trip empty history");

  history.Record({"いじでも", "維持でも", "意地でも", "ひんいを", "たもつ"});
  const auto encoded = history.Serialize();
  restored = CorrectionHistory::Deserialize(encoded);
  Require(restored && restored->entries().size() == 1 &&
              restored->entries()[0].rejected == "維持でも" &&
              restored->entries()[0].accepted == "意地でも" &&
              MatchesCorrection(restored->entries()[0], "いじでも", "ひんいを", "") &&
              restored->Serialize() == encoded,
          "round-trip one correction including both contextual anchors");
  for (std::size_t size = 0; size < encoded.size(); ++size) {
    Require(!CorrectionHistory::Deserialize(encoded.substr(0, size)),
            "reject truncated correction data");
  }
  Require(!CorrectionHistory::Deserialize(encoded + 'x') &&
              !CorrectionHistory::Deserialize(std::string(
                  CorrectionHistory::kMaxSerializedBytes + 1, 'x')),
          "reject trailing and oversized correction data");
  auto damaged = encoded;
  damaged[0] = 'x';
  Require(!CorrectionHistory::Deserialize(damaged), "check the format version");
  damaged = encoded;
  damaged[8] = static_cast<char>(0xff);
  Require(!CorrectionHistory::Deserialize(damaged), "check each field length");
  damaged = encoded;
  damaged[10] = static_cast<char>(0xff);
  Require(!CorrectionHistory::Deserialize(damaged), "check serialized UTF-8");
  damaged = encoded;
  damaged[6] = 2;
  damaged += encoded.substr(8);
  Require(!CorrectionHistory::Deserialize(damaged), "reject duplicate keys on disk");
}

void TestInvalidRecords() {
  CorrectionHistory history;
  history.Record({"", "維持", "意地", "", ""});
  history.Record({"いじ", "", "意地", "", ""});
  history.Record({"いじ", "維持", "", "", ""});
  history.Record({"いじ", "維持", "維持", "", ""});
  history.Record({"いじ", "維持", "意地", "\xff", ""});
  history.Record({"いじ", "維持", std::string("意地\0", 7), "", ""});
  history.Record({"いじ", "維持",
                  std::string(CorrectionHistory::kMaxFieldBytes + 1, 'x'), "", ""});
  Require(history.empty(), "ignore invalid, oversized, and unchanged corrections");
}

}  // namespace

int main() {
  TestMatching();
  TestRetypedCorrection();
  TestReplacementAndBounds();
  TestChainedCorrections();
  TestSerialization();
  TestInvalidRecords();
}
