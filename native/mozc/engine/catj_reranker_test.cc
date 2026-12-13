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
