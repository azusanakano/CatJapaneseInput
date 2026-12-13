#include "win32/tip/catj_context_preview_window.h"

#include <roapi.h>
#include <windows.h>
#include <wil/resource.h>
#include <windows.ui.viewmanagement.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace mozc::win32::tsf {
namespace {

constexpr BYTE kBackgroundOpacity = 153;
constexpr UINT kTextFormat = DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL;

POINT PreviewOrigin(const RECT& work, const RECT& editor,
                    const std::optional<RECT>& caret, SIZE size, LONG gap) {
  const LONG max_left = work.right - size.cx;
  const LONG max_top = work.bottom - size.cy;
  LONG left = editor.right - size.cx - gap;
  LONG top = editor.top + gap;
  if (caret) {
    // A collapsed TSF range can extend to the right edge of the editor.
    left = caret->left + gap;
    if (left > max_left) {
      left = caret->left - gap - size.cx;
    }
    top = caret->top - gap - size.cy;
    if (top < work.top) {
      top = caret->bottom + gap;
    }
  }
  return {std::clamp(left, work.left, max_left),
          std::clamp(top, work.top, max_top)};
}

void ApplyPreviewColors(std::span<uint32_t> pixels,
                        CatjContextPreviewWindow::Colors colors) {
  // The GDI mask contains glyph coverage. Composite the fully colored ink
  // over the translucent background before handing the DIB to Windows.
  std::array<uint32_t, 256> shades;
  for (uint32_t coverage = 0; coverage < shades.size(); ++coverage) {
    const uint32_t background_weight =
        (colors.background_opacity * (255 - coverage) + 127) / 255;
    const auto channel = [coverage, background_weight](BYTE ink, BYTE paper) {
      return (ink * coverage + paper * background_weight + 127) / 255;
    };
    const uint32_t red =
        channel(GetRValue(colors.foreground), GetRValue(colors.background));
    const uint32_t green =
        channel(GetGValue(colors.foreground), GetGValue(colors.background));
    const uint32_t blue =
        channel(GetBValue(colors.foreground), GetBValue(colors.background));
    shades[coverage] =
        ((coverage + background_weight) << 24) | (red << 16) |
        (green << 8) | blue;
  }
  for (uint32_t& pixel : pixels) {
    const uint32_t coverage =
        ((pixel & 0xff) + ((pixel >> 8) & 0xff) + ((pixel >> 16) & 0xff)) / 3;
    pixel = shades[coverage];
  }
}

}  // namespace

CatjContextPreviewWindow::Colors CatjContextPreviewWindow::GetSystemColors() {
  const Colors system_colors = {::GetSysColor(COLOR_WINDOW),
                                       ::GetSysColor(COLOR_WINDOWTEXT),
                                kBackgroundOpacity};
  HIGHCONTRASTW contrast = {};
  contrast.cbSize = sizeof(contrast);
  if (::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast,
                              0) &&
      (contrast.dwFlags & HCF_HIGHCONTRASTON)) {
    return {system_colors.background, system_colors.foreground, 255};
  }

  namespace ui = ABI::Windows::UI;
  namespace view = ui::ViewManagement;
  using Microsoft::WRL::ComPtr;
  using Microsoft::WRL::Wrappers::HStringReference;
  Microsoft::WRL::Wrappers::RoInitializeWrapper apartment(RO_INIT_SINGLETHREADED);
  const HRESULT init_result = apartment;
  if (FAILED(init_result) && init_result != RPC_E_CHANGED_MODE) {
    return system_colors;
  }
  ComPtr<IInspectable> instance;
  ComPtr<view::IUISettings3> settings;
  ui::Color background = {}, foreground = {};
  if (FAILED(::RoActivateInstance(
          HStringReference(
              RuntimeClass_Windows_UI_ViewManagement_UISettings).Get(),
          &instance)) ||
      FAILED(instance.As(&settings)) ||
      FAILED(settings->GetColorValue(view::UIColorType_Background,
                                     &background)) ||
      FAILED(settings->GetColorValue(view::UIColorType_Foreground,
                                     &foreground))) {
    return system_colors;
  }
  return {RGB(background.R, background.G, background.B),
          RGB(foreground.R, foreground.G, foreground.B), kBackgroundOpacity};
}

CatjContextPreviewWindow::~CatjContextPreviewWindow() { Hide(); }

void CatjContextPreviewWindow::Hide() {
  if (const HWND window = std::exchange(window_, nullptr)) {
    ::DestroyWindow(window);
  }
}

void CatjContextPreviewWindow::Show(HWND editor, const std::wstring& text,
                                   std::optional<RECT> caret, Colors colors) {
  Hide();
  const HWND owner = ::GetAncestor(editor, GA_ROOT);
  const HMONITOR display =
      caret ? ::MonitorFromPoint(POINT{caret->left, caret->top},
                                 MONITOR_DEFAULTTONEAREST)
            : ::MonitorFromWindow(editor, MONITOR_DEFAULTTONEAREST);
  RECT editor_rect = {};
  MONITORINFO monitor = {};
  monitor.cbSize = sizeof(monitor);
  if (!owner || text.empty() || !::GetWindowRect(editor, &editor_rect) ||
      !::GetMonitorInfoW(display, &monitor)) {
    return;
  }

  const UINT dpi = ::GetDpiForWindow(editor);
  const int scale = dpi == 0 ? USER_DEFAULT_SCREEN_DPI : static_cast<int>(dpi);
  const LONG margin = ::MulDiv(12, scale, USER_DEFAULT_SCREEN_DPI);
  const LONG gap = caret ? ::MulDiv(8, scale, USER_DEFAULT_SCREEN_DPI) : margin;
  RECT work = monitor.rcWork;
  ::InflateRect(&work, -margin, -margin);
  const LONG width = std::min<LONG>(::MulDiv(480, scale, USER_DEFAULT_SCREEN_DPI),
                                    work.right - work.left);
  const LONG max_height = work.bottom - work.top;
  if (width <= 2 * margin || max_height <= 2 * margin) {
    return;
  }

  wil::unique_hdc dc(::CreateCompatibleDC(nullptr));
  if (!dc) {
    return;
  }
  NONCLIENTMETRICSW metrics = {};
  metrics.cbSize = sizeof(metrics);
  wil::unique_hfont font;
  if (::SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics),
                                   &metrics, 0, scale)) {
    metrics.lfMessageFont.lfQuality = ANTIALIASED_QUALITY;
    font.reset(::CreateFontIndirectW(&metrics.lfMessageFont));
  }
  const auto old_font = wil::SelectObject(
      dc.get(), font ? font.get() : ::GetStockObject(DEFAULT_GUI_FONT));

  RECT text_rect = {0, 0, width - 2 * margin, 0};
  const LONG text_height =
      ::DrawTextW(dc.get(), text.c_str(), -1, &text_rect,
                  kTextFormat | DT_CALCRECT);
  if (text_height <= 0) {
    return;
  }
  SIZE size = {width, std::min<LONG>(text_height + 2 * margin, max_height)};
  POINT origin = PreviewOrigin(work, editor_rect, caret, size, gap);

  BITMAPINFO bitmap_info = {};
  bitmap_info.bmiHeader.biSize = sizeof(bitmap_info.bmiHeader);
  bitmap_info.bmiHeader.biWidth = size.cx;
  bitmap_info.bmiHeader.biHeight = -size.cy;
  bitmap_info.bmiHeader.biPlanes = 1;
  bitmap_info.bmiHeader.biBitCount = 32;
  bitmap_info.bmiHeader.biCompression = BI_RGB;
  void* pixels = nullptr;
  wil::unique_hbitmap bitmap(::CreateDIBSection(
      nullptr, &bitmap_info, DIB_RGB_COLORS, &pixels, nullptr, 0));
  if (!bitmap) {
    return;
  }
  const auto old_bitmap = wil::SelectObject(dc.get(), bitmap.get());
  window_ = ::CreateWindowExW(
      WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
      L"STATIC", nullptr, WS_POPUP | WS_DISABLED, origin.x, origin.y, size.cx,
      size.cy, owner, nullptr, nullptr, nullptr);
  if (!window_) {
    return;
  }
  const RECT surface = {0, 0, size.cx, size.cy};
  ::FillRect(dc.get(), &surface,
             static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH)));
  ::FrameRect(dc.get(), &surface,
              static_cast<HBRUSH>(::GetStockObject(WHITE_BRUSH)));
  ::SetBkMode(dc.get(), TRANSPARENT);
  ::SetTextColor(dc.get(), RGB(255, 255, 255));
  text_rect = {margin, margin, size.cx - margin, size.cy - margin};
  ::DrawTextW(dc.get(), text.c_str(), -1, &text_rect, kTextFormat);
  ::GdiFlush();
  ApplyPreviewColors({static_cast<uint32_t*>(pixels),
                      static_cast<size_t>(size.cx) * size.cy},
                     colors);

  // The bitmap supplies the window contents without subclassing a host window.
  POINT source = {};
  BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  if (!::UpdateLayeredWindow(window_, nullptr, &origin, &size, dc.get(),
                             &source, 0, &blend, ULW_ALPHA) ||
      !::SetWindowPos(window_, HWND_TOP, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                          SWP_SHOWWINDOW)) {
    Hide();
  }
}

}  // namespace mozc::win32::tsf
