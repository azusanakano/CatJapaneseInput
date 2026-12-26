#ifndef MOZC_WIN32_CATJ_INPUT_SCOPE_H_
#define MOZC_WIN32_CATJ_INPUT_SCOPE_H_

#include <windows.h>
#include <inputscope.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace mozc::win32::tip_rust {

// Borrow the Windows SDK's 32-bit scope values for one Rust call. See
// rust/tip/scope.rs. The actual numeric codes must agree on x86 and x64.
static_assert(sizeof(InputScope) == sizeof(int32_t) && IS_DEFAULT == 0 &&
              IS_PASSWORD == 31 && IS_PRIVATE == 61 &&
              IS_NUMERIC_PASSWORD == 63 && IS_NUMERIC_PIN == 64 &&
              IS_ALPHANUMERIC_PIN == 65 && IS_ALPHANUMERIC_PIN_SET == 66);

struct ScopePolicy {
  bool non_normal, private_input, credential, explicit_normal, readable, history;
};
static_assert(sizeof(ScopePolicy) == 6);

extern "C" {
void catj_tip_classify(const InputScope*, size_t, HRESULT, uint8_t, bool, bool,
                       bool, ScopePolicy*);
bool catj_tip_backing(const InputScope*, size_t, HRESULT, HRESULT, bool);
}

inline ScopePolicy Classify(std::span<const InputScope> scopes,
                            HRESULT status = S_OK, uint8_t failure = 0,
                            bool same = false, bool trusted = false,
                            bool tested_notepad = false) {
  ScopePolicy result{};
  catj_tip_classify(scopes.data(), scopes.size(), status, failure, same, trusted,
                    tested_notepad, &result);
  return result;
}

}  // namespace mozc::win32::tip_rust
#endif  // MOZC_WIN32_CATJ_INPUT_SCOPE_H_
