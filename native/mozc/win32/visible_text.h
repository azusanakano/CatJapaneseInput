#ifndef MOZC_WIN32_CATJ_VISIBLE_TEXT_H_
#define MOZC_WIN32_CATJ_VISIBLE_TEXT_H_

#include <windows.h>
#include <uiautomationclient.h>
#include <wil/com.h>

#include <cstdint>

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

// The Rust reader passes a borrowed output handle for this call. All UIA
// objects, including the event registrations, stay on the COM apartment.
class CatjVisibleText {
 public:
  explicit CatjVisibleText(IUIAutomation* automation);
  ~CatjVisibleText();
  bool Capture(const CatjCaptureTarget& target, uint64_t generation,
               bool new_target, void* result);
  void Reset();

 private:
  wil::com_ptr_nothrow<IUIAutomation> automation_;
  wil::com_ptr_nothrow<IUIAutomationElement> edit_;
  wil::com_ptr_nothrow<IUIAutomationElement> document_;
};

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_VISIBLE_TEXT_H_
