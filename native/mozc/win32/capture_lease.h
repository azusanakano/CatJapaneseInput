#ifndef MOZC_WIN32_CATJ_CAPTURE_LEASE_H_
#define MOZC_WIN32_CATJ_CAPTURE_LEASE_H_

namespace mozc::win32 {

// Only the owning TIP grants permission while its composition is active.
// The window property holds an opaque generation and contains no text.
inline constexpr wchar_t kCatjCaptureLease[] =
    L"CatJapaneseInput.CaretContextLease.6368";

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_CAPTURE_LEASE_H_
