#ifndef MOZC_WIN32_CATJ_CARET_CONTEXT_H_
#define MOZC_WIN32_CATJ_CARET_CONTEXT_H_

#include <cstdint>

#include "protocol/commands.pb.h"

namespace mozc::win32 {

// Called by the session thread. UI Automation runs on a separate MTA.
void ScheduleCatjCapture(uint64_t session, int32_t focus_revision,
                         const commands::CatjCaptureAnchor& anchor,
                         bool include_visible);
void DiscardCatjCapture(uint64_t session);
void MergeCatjCapture(uint64_t session, int32_t focus_revision,
                      bool include_visible, commands::Context& context);

}  // namespace mozc::win32

#endif  // MOZC_WIN32_CATJ_CARET_CONTEXT_H_
