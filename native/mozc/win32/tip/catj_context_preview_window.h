#ifndef MOZC_WIN32_TIP_CATJ_CONTEXT_PREVIEW_WINDOW_H_
#define MOZC_WIN32_TIP_CATJ_CONTEXT_PREVIEW_WINDOW_H_

#include <windows.h>

#include <optional>
#include <string>

namespace mozc::win32::tsf {

// Owns the non-activating preview for the current TSF input thread.
class CatjContextPreviewWindow {
 public:
  CatjContextPreviewWindow() = default;
  CatjContextPreviewWindow(const CatjContextPreviewWindow&) = delete;
  CatjContextPreviewWindow& operator=(const CatjContextPreviewWindow&) = delete;
  ~CatjContextPreviewWindow();

  struct Colors {
    COLORREF background;
    COLORREF foreground;
    BYTE background_opacity;
  };
  static Colors GetSystemColors();

  void Show(HWND editor, const std::wstring& text, std::optional<RECT> caret,
            Colors colors);
  void Hide();

 private:
  HWND window_ = nullptr;
};

}  // namespace mozc::win32::tsf

#endif  // MOZC_WIN32_TIP_CATJ_CONTEXT_PREVIEW_WINDOW_H_
