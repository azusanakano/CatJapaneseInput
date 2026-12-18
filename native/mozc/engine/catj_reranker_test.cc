#include "engine/catj_reranker.h"

#include <chrono>
#include <cstdint>
#include <limits>
#include <thread>

#include "converter/attribute.h"
#include "converter/segments.h"
#include "testing/gunit.h"

namespace mozc::engine {
namespace {

using ::mozc::converter::Attribute;
using TimePoint = std::chrono::steady_clock::time_point;

Segment& AddSegment(Segments& segments,
                    Segment::SegmentType type = Segment::FREE) {
  Segment* segment = segments.add_segment();
  segment->set_key("reading");
  segment->set_segment_type(type);
  return *segment;
}

void AddCandidate(Segment& segment, const char* value,
                  uint32_t attributes = Attribute::DEFAULT_ATTRIBUTE) {
  auto* candidate = segment.add_candidate();
  candidate->key = "reading";
  candidate->value = value;
  candidate->attributes = attributes;
}

TEST(CatjRerankerTest, WordCompletionIsSelectableAndPreservesExistingMetadata) {
  Segments segments;
  auto& s = AddSegment(segments);
  s.set_key("せんた");
  AddCandidate(s, "選択");
  s.mutable_candidate(0)->key = "せんたく";
  AddCandidate(s, "選択肢");
  const catj::WordPrediction wash[] = {{"せんたく", "洗濯", 3, 1}};
  ApplyWordPrediction(segments, wash, 3);
  ASSERT_EQ(s.candidates_size(), 3);
  EXPECT_EQ(s.candidate(0).value, "洗濯");
  EXPECT_EQ(s.candidate(0).content_key, "せんたく");
  EXPECT_TRUE(s.candidate(0).attributes & Attribute::USER_HISTORY_PREDICTION);
  s.mutable_candidate(1)->lid = 55;
  const catj::WordPrediction choice[] = {{"せんたく", "選択", 1, 2}};
  ApplyWordPrediction(segments, choice, 3);
  EXPECT_EQ(s.candidate(0).lid, 55);
  EXPECT_EQ(s.candidates_size(), 3);
  s.mutable_candidate(0)->attributes = Attribute::USER_DICTIONARY;
  ApplyWordPrediction(segments, wash, 3);
  EXPECT_EQ(s.candidate(0).value, "選択");
}

TEST(CatjRerankerTest, IneligibleWordCannotReplaceOrDropAProtectedCandidate) {
  Segments segments;
  auto& s = AddSegment(segments);
  s.set_key("せんた");
  AddCandidate(s, "選択");
  AddCandidate(s, "固定", Attribute::NO_MODIFICATION);
  const catj::WordPrediction wash[] = {{"せんたく", "洗濯", 3, 1}};
  ApplyWordPrediction(segments, wash, 2);
  EXPECT_EQ(s.candidate(1).value, "固定");
  EXPECT_EQ(s.candidates_size(), 2);
  s.set_key("ふく");
  ApplyWordPrediction(segments, wash, 3);
  EXPECT_EQ(s.candidate(0).value, "選択");
}

TEST(CatjRerankerTest, ClearerPrefixMatchCanWinWithoutRelearningEverySynonym) {
  Segments segments;
  auto& s = AddSegment(segments);
  s.set_key("かい");
  AddCandidate(s, "会場");
  s.mutable_candidate(0)->key = "かいじょう";
  AddCandidate(s, "会議");
  s.mutable_candidate(1)->key = "かいぎ";
  const catj::WordPrediction learned[] = {
      {"かいぎ", "会議", 1, 0}, {"かいじょう", "会場", 1, 0}};
  ApplyWordPrediction(segments, learned, 3);
  EXPECT_EQ(s.candidate(0).value, "会議");
}

TEST(CatjRerankerTest, PromotesLeftmostAndPreservesProtectedPositions) {
  Segments segments;
  Segment& fixed = AddSegment(segments, Segment::FIXED_VALUE);
  AddCandidate(fixed, "fixed-first");
  AddCandidate(fixed, "best");
  Segment& left = AddSegment(segments);
  AddCandidate(left, "base");
  AddCandidate(left, "protected", Attribute::USER_DICTIONARY);
  AddCandidate(left, "middle");
  AddCandidate(left, "best");
  Segment& right = AddSegment(segments);
  AddCandidate(right, "base");
  AddCandidate(right, "best");

  EXPECT_TRUE(TryRerankCatjCandidates(
      segments, catj::Mode::kConversion, [](const catj::CandidateFeatures& candidate, size_t) {
        EXPECT_NE(candidate.candidate_value, "protected");
        return candidate.candidate_value == "best" ? 2.0 : 0.0;
      },
      TimePoint::max()));
  EXPECT_EQ(fixed.candidate(0).value, "fixed-first");
  EXPECT_EQ(left.candidate(0).value, "best");
  EXPECT_EQ(left.candidate(1).value, "protected");
  EXPECT_EQ(left.candidate(1).attributes, Attribute::USER_DICTIONARY);
  EXPECT_EQ(left.candidate(2).value, "base");
  EXPECT_EQ(left.candidate(3).value, "middle");
  EXPECT_EQ(right.candidate(0).value, "base");
}

TEST(CatjRerankerTest, AppliesOnlyRelevantConfirmedCorrections) {
  Segments segments;
  Segment& previous = AddSegment(segments);
  previous.set_key("ひんいを");
  Segment& segment = AddSegment(segments);
  segment.set_key("いじでも");
  AddCandidate(segment, "維持でも");
  AddCandidate(segment, "保護された候補", Attribute::USER_DICTIONARY);
  AddCandidate(segment, "意地でも");
  for (int i = 0; i < segment.candidates_size(); ++i) {
    segment.mutable_candidate(i)->key = "いじでも";
  }
  catj::CorrectionHistory history;
  history.Record({"いじでも", "維持でも", "保護された候補", "ひんいを", ""});
  EXPECT_FALSE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  history.Record({"いじでも", "維持でも", "意地でも", "ひんいを", ""});

  EXPECT_FALSE(TryRerankCatjCorrection(segments, history, TimePoint::min()));
  previous.set_key("れべるを");
  EXPECT_FALSE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "維持でも");
  previous.set_key("ひんいを");
  EXPECT_TRUE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "意地でも");
  EXPECT_EQ(segment.candidate(1).value, "保護された候補");
  EXPECT_EQ(segment.candidate(2).value, "維持でも");
}

TEST(CatjRerankerTest, MatchesCanonicallyEquivalentCandidateValues) {
  Segments segments;
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "\u304b\u3099");
  AddCandidate(segment, "\u306f\u3099");
  catj::CorrectionHistory history;
  history.Record({"reading", "が", "ば", "", ""});

  EXPECT_TRUE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "\u306f\u3099");
}

TEST(CatjRerankerTest, PrefersExactContextOverNewerPartialMatch) {
  Segments segments;
  AddSegment(segments).set_key("ウタヲ");
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "読む");
  AddCandidate(segment, "詠む");
  AddCandidate(segment, "よむ");
  catj::CorrectionHistory history;
  history.Record({"reading", "読む", "詠む", "うたを", ""});
  history.Record({"reading", "読む", "よむ", "このうたを", ""});
  ASSERT_TRUE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "詠む");

  // The exact choice also takes precedence when it confirms the head.
  history.Record({"reading", "詠む", "よむ", "そのうたを", ""});
  EXPECT_FALSE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "詠む");
}

TEST(CatjRerankerTest, RemembersOriginalHeadAcrossConfirmedSelections) {
  Segments segments;
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "橋");
  AddCandidate(segment, "箸");
  AddCandidate(segment, "端");
  catj::CorrectionHistory history;
  auto first = CatjInitialChoice(segments, 0);
  first.accepted = "箸";
  history.Record(first);
  CatjAppliedCorrection applied;
  ASSERT_TRUE(TryRerankCatjCorrection(segments, history, TimePoint::max(), &applied));
  auto second = CatjInitialChoice(segments, 0, applied);
  EXPECT_EQ(second.rejected, "箸");
  second.accepted = "端";
  history.Record(second);
  auto restored = catj::CorrectionHistory::Deserialize(history.Serialize());
  ASSERT_TRUE(restored.has_value());
  ASSERT_EQ(restored->entries().size(), 1);
  EXPECT_EQ(restored->entries().front().rejected, "橋");

  segment.swap_candidates(0, 1);
  ASSERT_TRUE(TryRerankCatjCorrection(segments, *restored, TimePoint::max(), &applied));
  EXPECT_EQ(segment.candidate(0).value, "端");
  auto revert = CatjInitialChoice(segments, 0, applied);
  revert.accepted = "橋";
  restored->Record(revert);
  ASSERT_EQ(restored->entries().size(), 1);
  EXPECT_EQ(restored->entries().front().rejected, "端");
  EXPECT_EQ(restored->entries().front().accepted, "橋");
  segment.swap_candidates(0, 2);
  EXPECT_FALSE(TryRerankCatjCorrection(segments, *restored, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "橋");
}

TEST(CatjRerankerTest, KeepsNewBaselineWhenPreviousHeadWasAbsent) {
  Segments segments;
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "箸");
  AddCandidate(segment, "端");
  catj::CorrectionHistory history;
  history.Record({"reading", "橋", "箸", "", ""});
  CatjAppliedCorrection applied;
  EXPECT_FALSE(TryRerankCatjCorrection(segments, history, TimePoint::max(), &applied));
  auto choice = CatjInitialChoice(segments, 0, applied);
  choice.accepted = "端";
  history.Record(choice);
  ASSERT_EQ(history.entries().size(), 1);
  EXPECT_EQ(history.entries().front().rejected, "箸");
  EXPECT_TRUE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "端");
}

TEST(CatjRerankerTest, DoesNotChainAChoiceAcrossDifferentContexts) {
  Segments segments;
  Segment& previous = AddSegment(segments);
  previous.set_key("うたを");
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "読む");
  AddCandidate(segment, "詠む");
  AddCandidate(segment, "よむ");
  catj::CorrectionHistory history;
  history.Record({"reading", "読む", "詠む", "うたを", ""});
  CatjAppliedCorrection applied;
  ASSERT_TRUE(TryRerankCatjCorrection(segments, history, TimePoint::max(), &applied));
  segment.swap_candidates(0, 1);
  previous.set_key("そのうたを");
  ASSERT_TRUE(TryRerankCatjCorrection(segments, history, TimePoint::max(), &applied));
  auto choice = CatjInitialChoice(segments, 1, applied);
  choice.accepted = "よむ";
  history.Record(choice);
  ASSERT_EQ(history.entries().size(), 2);
  EXPECT_EQ(history.entries().front().accepted, "詠む");
  EXPECT_EQ(history.entries().back().rejected, "詠む");
  EXPECT_EQ(history.entries().back().accepted, "よむ");
}

TEST(CatjRerankerTest, DoesNotOverrideALaterCorrectionAffirmingTheHead) {
  Segments segments;
  AddSegment(segments).set_key("ひんいを");
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "first");
  AddCandidate(segment, "second");
  AddSegment(segments).set_key("たもつ");
  catj::CorrectionHistory history;
  history.Record({"reading", "first", "second", "ひんいを", ""});
  ASSERT_TRUE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  segment.swap_candidates(0, 1);
  history.Record({"reading", "second", "first", "", "たもつ"});
  ASSERT_EQ(history.entries().size(), 2);
  EXPECT_FALSE(TryRerankCatjCorrection(segments, history, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "first");
}

TEST(CatjRerankerTest, DoesNotReplaceACandidateAfterItsDeadline) {
  Segments segments;
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "base");
  AddCandidate(segment, "best");
  const TimePoint deadline = std::chrono::steady_clock::now() +
                             std::chrono::milliseconds(25);
  EXPECT_FALSE(TryRerankCatjCandidates(
      segments, catj::Mode::kConversion, [&](const catj::CandidateFeatures& candidate, size_t) {
        if (candidate.candidate_value == "base") return 0.0;
        std::this_thread::sleep_until(deadline);
        return 2.0;
      }, deadline));
  EXPECT_EQ(segment.candidate(0).value, "base");
}

TEST(CatjRerankerTest, NeverScoresPastEightNormalSlots) {
  Segments segments;
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "base");
  AddCandidate(segment, "protected", Attribute::COMMAND_CANDIDATE);
  for (int i = 0; i < 7; ++i) AddCandidate(segment, "ordinary");
  AddCandidate(segment, "ninth");
  int scored = 0;
  EXPECT_FALSE(TryRerankCatjCandidates(
      segments, catj::Mode::kConversion, [&](const catj::CandidateFeatures& candidate, size_t) {
        ++scored;
        EXPECT_NE(candidate.candidate_value, "ninth");
        return 0.0;
      }, TimePoint::max()));
  EXPECT_EQ(scored, 8);
  EXPECT_EQ(segment.candidate(0).value, "base");
}

TEST(CatjRerankerTest, KeepsCrossSegmentAndPartialCandidatesInTheirSlots) {
  Segments segments;
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "base");
  AddCandidate(segment, "cross-segment");
  segment.mutable_candidate(1)->converted_segment_count = 2;
  AddCandidate(segment, "partial", Attribute::PARTIALLY_KEY_CONSUMED);
  AddCandidate(segment, "best");
  AddCandidate(AddSegment(segments), "next");
  EXPECT_TRUE(TryRerankCatjCandidates(
      segments, catj::Mode::kConversion, [](const catj::CandidateFeatures& candidate, size_t) {
        EXPECT_NE(candidate.candidate_value, "cross-segment");
        EXPECT_NE(candidate.candidate_value, "partial");
        return candidate.candidate_value == "base" ? 0.0 : 2.0;
      }, TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "best");
  EXPECT_EQ(segment.candidate(1).value, "cross-segment");
  EXPECT_EQ(segment.candidate(2).value, "partial");
  EXPECT_EQ(segment.candidate(3).value, "base");
}

TEST(CatjRerankerTest, RejectsInvalidScoresAndExpirations) {
  Segments segments;
  Segment& segment = AddSegment(segments);
  AddCandidate(segment, "base");
  AddCandidate(segment, "best");
  EXPECT_FALSE(TryRerankCatjCandidates(
      segments, catj::Mode::kConversion, [](const catj::CandidateFeatures& candidate, size_t) {
        return candidate.candidate_value == "base"
                   ? std::numeric_limits<double>::quiet_NaN()
                   : 1.0;
      }, TimePoint::max()));
  int scored = 0;
  EXPECT_FALSE(TryRerankCatjCandidates(
      segments, catj::Mode::kConversion, [&](const catj::CandidateFeatures&, size_t) {
        ++scored;
        return 1.0;
      }, TimePoint::min()));
  EXPECT_EQ(scored, 0);
  EXPECT_EQ(segment.candidate(0).value, "base");
}

TEST(CatjRerankerTest, CollectsOtherSegmentsOfTheCurrentSentence) {
  Segments segments;
  AddCandidate(AddSegment(segments), "夕食で");
  AddCandidate(AddSegment(segments), "箸");
  AddCandidate(AddSegment(segments), "を");
  AddCandidate(AddSegment(segments), "使う");

  const auto context = GetCatjCompositionContext(segments, 1);
  EXPECT_EQ(context.before, "夕食で");
  EXPECT_EQ(context.after, "を使う");
}

TEST(CatjRerankerTest, PredictsWithFullReadingAndPreservesOtherSlots) {
  Segments segments;
  Segment& segment = AddSegment(segments);
  segment.set_key("かいと");
  AddCandidate(segment, "回答");
  AddCandidate(segment, "海");
  AddCandidate(segment, "解凍", Attribute::PARTIALLY_KEY_CONSUMED);
  AddCandidate(segment, "解凍");
  segment.mutable_candidate(0)->key = "かいとう";
  segment.mutable_candidate(1)->key = "かい";
  segment.mutable_candidate(2)->key = "かいとう";
  segment.mutable_candidate(3)->key = "カイトウ";

  EXPECT_TRUE(TryRerankCatjCandidates(
      segments, catj::Mode::kPrediction,
      [](const catj::CandidateFeatures& candidate, size_t index) {
        EXPECT_EQ(index, 0);
        EXPECT_NE(candidate.candidate_index, 1);
        EXPECT_NE(candidate.candidate_index, 2);
        return candidate.candidate_value == "解凍" ? 2.0 : 0.0;
      },
      TimePoint::max()));
  EXPECT_EQ(segment.candidate(0).value, "解凍");
  EXPECT_EQ(segment.candidate(1).value, "海");
  EXPECT_EQ(segment.candidate(2).attributes, Attribute::PARTIALLY_KEY_CONSUMED);
  EXPECT_EQ(segment.candidate(3).value, "回答");
}

}  // namespace
}  // namespace mozc::engine
