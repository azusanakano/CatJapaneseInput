#include "catj_rust.h"

#include "catj_correction_history.h"

namespace mozc::catj::rust {

CorrectionView View(const Correction& item) {
  return {Bytes(item.reading), Bytes(item.rejected), Bytes(item.accepted),
          Bytes(item.preceding_reading), Bytes(item.following_reading),
          Bytes(item.original_head)};
}

SegmentView View(const CommittedSegment& item) {
  return {Bytes(item.reading), Bytes(item.value)};
}

Correction Copy(const CorrectionView& item) {
  return {item.reading.str(), item.rejected.str(), item.accepted.str(),
          item.preceding_reading.str(), item.following_reading.str(),
          item.original_head.str()};
}

}  // namespace mozc::catj::rust
