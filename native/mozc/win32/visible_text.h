#ifndef MOZC_WIN32_CATJ_VISIBLE_TEXT_H_
#define MOZC_WIN32_CATJ_VISIBLE_TEXT_H_

#include <windows.h>
#include <uiautomationclient.h>
#include <wil/com.h>

#include <cstdint>
#include <functional>
#include <optional>

namespace mozc::win32 {

// Mirror visible.rs. No protobuf, COM or client-owned text crosses threads.
struct CatjCaptureTarget {
  uint64_t session, window, lease;
  int32_t revision;
  uint32_t process, thread;
  POINT caret;
  bool has_caret, include_visible;
};
static_assert(sizeof(CatjCaptureTarget) == 48);
static_assert(sizeof(POINT) == 8 && sizeof(RECT) == 16);

HWND CatjForegroundRoot(const CatjCaptureTarget& target);
bool CatjHasLease(const CatjCaptureTarget& target);
// Borrow a provider's UIA array. Only a single rectangle is usable.
std::optional<RECT> CatjBoundingRectangle(SAFEARRAY* coordinates);

// Focus and password checks call the provider, which may re-enter the IME or
// deliver an invalidation. Always check the cheap local conditions again.
struct CatjTextAccess {
  std::function<bool()> current;
  std::function<bool()> focused;

  bool Verified() const { return current() && focused() && current(); }

  template <class Range>
  bool Read(Range* range, int limit, BSTR* text) const {
    return Verified() && SUCCEEDED(range->GetText(limit, text));
  }
};

// The Rust reader passes a borrowed output handle for this call. All UIA
// objects, including the event registrations, stay on the COM apartment.
class CatjVisibleText {
 public:
  explicit CatjVisibleText(IUIAutomation* automation);
  ~CatjVisibleText();
  bool Capture(const CatjCaptureTarget& target, uint64_t generation, uint64_t epoch,
               bool new_target, void* result);
  void Reset();

 private:
  wil::com_ptr_nothrow<IUIAutomation> automation_;
  wil::com_ptr_nothrow<IUIAutomationElement> edit_;
  wil::com_ptr_nothrow<IUIAutomationElement> document_;
};

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_VISIBLE_TEXT_H_
