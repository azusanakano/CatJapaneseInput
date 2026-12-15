#ifndef MOZC_CATJ_CATJ_RUST_H_
#define MOZC_CATJ_CATJ_RUST_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace mozc::catj {
struct Correction;
struct CommittedSegment;

namespace rust {

// Mirror rust/src/lib.rs. All strings are length-delimited, including binary
// model data. A view never transfers ownership across the language boundary.
struct Bytes {
  const std::uint8_t* data = nullptr;
  std::size_t len = 0;

  Bytes() = default;
  Bytes(std::string_view value)
      : data(reinterpret_cast<const std::uint8_t*>(value.data())),
        len(value.size()) {}
  std::string_view view() const {
    if (!len) return {};
    return {reinterpret_cast<const char*>(data), len};
  }
  std::string str() const { return std::string(view()); }
};

struct CorrectionView {
  Bytes reading, rejected, accepted, preceding_reading, following_reading,
      original_head;
};

struct SegmentView {
  Bytes reading, value;
};

static_assert(std::is_trivially_copyable_v<Bytes> && std::is_standard_layout_v<Bytes>);
static_assert(sizeof(CorrectionView) == 6 * sizeof(Bytes));
static_assert(sizeof(SegmentView) == 2 * sizeof(Bytes));

CorrectionView View(const Correction& item);
SegmentView View(const CommittedSegment& item);
Correction Copy(const CorrectionView& item);

}  // namespace rust
}  // namespace mozc::catj

#endif  // MOZC_CATJ_CATJ_RUST_H_
