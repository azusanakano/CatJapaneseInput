// Standalone fixed-candidate experiment. One process per synthetic profile.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "catj_commit_tracker.h"
#include "converter/attribute.h"
#include "engine/catj_reranker.h"

namespace {
using mozc::Segment;
using mozc::Segments;
using mozc::catj::CommitTracker;
using mozc::catj::CommittedSegment;
using mozc::catj::Correction;
using mozc::catj::CorrectionHistory;
using mozc::converter::Attribute;

struct Frame {
  Segments segments;
  size_t focus = 0;
};

// Strings arrive as UTF-8 quoted fields, without control characters. The
// evaluation targets are deliberately absent from the probe protocol.
Frame ReadFrame() {
  Frame frame;
  size_t count;
  std::cin >> count >> frame.focus;
  if (count > 3 || frame.focus >= count) throw std::runtime_error("bad segment count");
  for (size_t i = 0; i < count; ++i) {
    auto* segment = frame.segments.add_segment();
    std::string reading;
    bool fixed;
    int size;
    std::cin >> std::quoted(reading) >> fixed >> size;
    if (size < 1 || size > 4096) throw std::runtime_error("bad candidate count");
    segment->set_key(reading);
    segment->set_segment_type(fixed ? Segment::FIXED_VALUE : Segment::FREE);
    for (int j = 0; j < size; ++j) {
      auto* candidate = segment->add_candidate();
      bool blocked, partial;
      std::cin >> std::quoted(candidate->key) >> std::quoted(candidate->value)
               >> blocked >> partial >> candidate->converted_segment_count;
      if (blocked) candidate->attributes |= Attribute::NO_MODIFICATION;
      if (partial) candidate->attributes |= Attribute::PARTIALLY_KEY_CONSUMED;
      // Original slot in the already scored list. Correction ranking ignores cost.
      candidate->cost = j;
    }
  }
  return frame;
}

// Supply an aligned, synthetic commit as if conversion had finished successfully.
// Confirm and drain it through the same tracker used by the session.
uint64_t Commit(CommitTracker& tracker, CorrectionHistory& history,
                const std::vector<CommittedSegment>& parts,
                std::vector<Correction> changes, bool acknowledge,
                uint64_t replaced_id = 0) {
  std::string text;
  for (const auto& part : parts) text += part.value;
  const auto id = tracker.Prepare(1, 1, text, std::move(changes), parts);
  if (acknowledge && !tracker.Confirm(id, 1, 1, text, false, replaced_id, 0)) {
    throw std::runtime_error("confirmation failed");
  }
  while (auto record = tracker.TakeReady()) {
    for (auto& change : record->corrections) history.Record(std::move(change));
  }
  return id;
}

CorrectionHistory Learn() {
  std::string method, choice;
  bool acknowledge;
  std::cin >> method >> std::quoted(choice) >> acknowledge;
  const auto [segments, focus] = ReadFrame();
  const auto& segment = segments.conversion_segment(focus);
  std::vector<CommittedSegment> parts;
  for (size_t i = 0; i < segments.conversion_segments_size(); ++i) {
    const auto& part = segments.conversion_segment(i);
    parts.push_back({part.candidate(0).key, part.candidate(0).value});
  }
  CommitTracker tracker;
  CorrectionHistory history;
  if (method == "retype") {
    const auto first = Commit(tracker, history, parts, {}, true);
    // Let FindRetypedCorrection compare the original key with the new reading.
    parts[focus] = {std::string(segment.key()), choice};
    Commit(tracker, history, parts, {}, acknowledge, first);
  } else if (method == "select") {
    auto correction = mozc::engine::CatjInitialChoice(segments, focus);
    std::vector<Correction> changes;
    for (int i = 1; i < segment.candidates_size(); ++i) {
      const auto& candidate = segment.candidate(i);
      if (candidate.value != choice) continue;
      if (!correction.reading.empty() &&
          mozc::engine::IsCatjCorrectionCandidate(segment, candidate)) {
        correction.accepted = choice;
        changes.push_back(std::move(correction));
      }
      parts[focus].value = choice;
      break;
    }
    Commit(tracker, history, parts, std::move(changes), acknowledge);
  } else {
    throw std::runtime_error("bad training action");
  }
  return history;
}

// Only the portable CATJC1 payload, in the fresh private working directory.
// This never invokes Windows profile discovery, storage, encryption or TSF.
CorrectionHistory Reload(const CorrectionHistory& learned) {
  constexpr auto path = "synthetic.catjc1";
  if (std::filesystem::exists(path)) throw std::runtime_error("profile is not empty");
  const auto bytes = learned.Serialize();
  std::ofstream out(path, std::ios::binary);
  out.write(bytes.data(), bytes.size());
  out.close();
  if (!out) throw std::runtime_error("profile write failed");
  std::ifstream in(path, std::ios::binary);
  const std::string saved{std::istreambuf_iterator<char>(in), {}};
  auto loaded = CorrectionHistory::Deserialize(saved);
  if (saved != bytes || !loaded) throw std::runtime_error("profile read failed");
  return std::move(*loaded);
}

void Rank(Frame frame, const CorrectionHistory& history) {
  mozc::engine::TryRerankCatjCorrection(
      frame.segments, history, std::chrono::steady_clock::time_point::max());
  const auto& segment = frame.segments.conversion_segment(frame.focus);
  for (int i = 0; i < segment.candidates_size(); ++i) {
    if (i) std::cout << ' ';
    std::cout << segment.candidate(i).cost;
  }
  std::cout << '\n';
}
}  // namespace

int main() try {
  std::cin.exceptions(std::ios::failbit | std::ios::badbit);
  const CorrectionHistory empty;
  const auto trained = Reload(Learn());
  std::cout << trained.entries().size() << '\n';
  size_t count;
  std::cin >> count;
  for (size_t i = 0; i < count; ++i) {
    const auto frame = ReadFrame();
    Rank(frame, empty);
    Rank(frame, trained);
  }
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
