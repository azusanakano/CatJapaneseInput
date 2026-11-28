#ifndef MOZC_WIN32_CATJ_VISIBLE_TEXT_H_
#define MOZC_WIN32_CATJ_VISIBLE_TEXT_H_

#include <windows.h>
#include <uiautomationclient.h>
#include <wil/com.h>

#include <functional>
#include <atomic>
#include <memory>
#include <optional>

#include "protocol/commands.pb.h"

namespace mozc::win32 {

// A UIA provider's text is reusable only while the host retains native focus.
HWND CatjForegroundRoot(const commands::CatjCaptureAnchor& anchor);

struct CatjCaptureResult {
  commands::Context text;
  std::optional<POINT> caret;
};

// The caller supplies a cancellation check used before calling GetText.
// All provider references belong to the worker apartment.
class CatjVisibleText {
 public:
  CatjVisibleText(IUIAutomation* automation,
                  std::shared_ptr<std::atomic<uint64_t>> events);
  ~CatjVisibleText();
  std::optional<CatjCaptureResult> Capture(
      const commands::CatjCaptureAnchor& anchor, bool include_visible,
      bool new_target, const std::function<bool()>& current);
  void Reset();

 private:
  wil::com_ptr_nothrow<IUIAutomation> automation_;
  wil::com_ptr_nothrow<IUIAutomationElement> edit_;
  wil::com_ptr_nothrow<IUIAutomationElement> document_;
  std::shared_ptr<std::atomic<uint64_t>> events_;
};

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_VISIBLE_TEXT_H_
