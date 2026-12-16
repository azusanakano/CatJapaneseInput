#ifndef MOZC_WIN32_CATJ_FIELD_CONTEXT_H_
#define MOZC_WIN32_CATJ_FIELD_CONTEXT_H_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace mozc::win32 {

struct CatjAcpSpan {
  long start;
  long end;
};

namespace tip_rust {
// These fixed-size structs mirror rust/tip/lib.rs. C++ owns the storage.
// Native TSF identities are compared as opaque numbers, never dereferenced.
struct Window {
  int64_t average;
  uint32_t level;
};
struct Suffix {
  uintptr_t document, field;
  int32_t end;
  uint16_t len;
  bool clipped;
  char text[768];
};
struct Retype {
  uintptr_t document, field;
  uint64_t id;
  CatjAcpSpan remaining;
  int32_t original_end, replacement_start, tail;
  uint8_t phase;
  bool pending, suffix_only;
};
static_assert(sizeof(Window) == 16);
static_assert(sizeof(Suffix) == 2 * sizeof(uintptr_t) + 776);
static_assert(sizeof(Retype) == 2 * sizeof(uintptr_t) + 32);

inline uintptr_t Id(const void* ptr) { return reinterpret_cast<uintptr_t>(ptr); }
extern "C" {
int32_t catj_tip_read_limit(const Window*);
void catj_tip_record(Window*, int64_t);
bool catj_tip_at(const Suffix*, uintptr_t, uintptr_t, int32_t);
void catj_tip_append(Suffix*, uintptr_t, uintptr_t, int32_t, int32_t,
                     const char*, size_t);
bool catj_tip_matches(const Retype*, uintptr_t, uintptr_t);
uint64_t catj_tip_commit(Retype*, uintptr_t, uintptr_t, CatjAcpSpan,
                         int32_t, uint64_t, uint32_t*);
void catj_tip_observe(Retype*, bool, int32_t, CatjAcpSpan,
                      const CatjAcpSpan*, const CatjAcpSpan*);
}
}  // namespace tip_rust

class CatjPrecedingReadWindow {
 public:
  int limit() const { return catj_tip_read_limit(&state_); }
  void Record(std::chrono::microseconds elapsed) {
    catj_tip_record(&state_, elapsed.count());
  }

 private:
  tip_rust::Window state_{};
};

class CatjCommittedText {
 public:
  std::string_view At(const void* document, const void* field, long start) const {
    if (!catj_tip_at(&state_, tip_rust::Id(document), tip_rust::Id(field), start)) {
      return {};
    }
    return {state_.text, state_.len};
  }
  bool clipped() const { return state_.clipped; }
  bool empty() const { return state_.len == 0; }
  void Clear() { state_ = {}; }
  void Append(const void* document, const void* field, long start, long end,
              std::string_view text) {
    catj_tip_append(&state_, tip_rust::Id(document), tip_rust::Id(field), start,
                    end, text.data(), text.size());
  }

 private:
  tip_rust::Suffix state_{};
};

class CatjRetypeTracker {
 public:
  struct Replacement {
    uint64_t commit_id = 0;
    uint32_t offset_utf16 = 0;
  };

  void Clear() { state_ = {}; }
  bool Active() const { return state_.id != 0; }
  bool Matches(const void* document, const void* field) const {
    return catj_tip_matches(&state_, tip_rust::Id(document), tip_rust::Id(field));
  }
  Replacement Commit(const void* document, const void* field, CatjAcpSpan span,
                     long document_end, uint64_t id) {
    Replacement replaced;
    replaced.commit_id = catj_tip_commit(&state_, tip_rust::Id(document),
        tip_rust::Id(field), span, document_end, id, &replaced.offset_utf16);
    return replaced;
  }
  void Observe(bool own, long document_end, CatjAcpSpan selection,
               std::optional<CatjAcpSpan> change,
               std::optional<CatjAcpSpan> composition) {
    catj_tip_observe(&state_, own, document_end, selection,
                     change ? &*change : nullptr, composition ? &*composition : nullptr);
  }

 private:
  tip_rust::Retype state_{};
};

}  // namespace mozc::win32
#endif  // MOZC_WIN32_CATJ_FIELD_CONTEXT_H_
