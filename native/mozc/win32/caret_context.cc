#include "win32/catj/caret_context.h"

#include <windows.h>
#include <uiautomationclient.h>
#include <wil/com.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>

#include "win32/catj/capture_lease.h"
#include "win32/catj/visible_text.h"

namespace mozc::win32 {
namespace {

using Target = CatjCaptureTarget;

// Callbacks and flat types mirror rust/src/visible.rs. A blocked UIA call
// belongs to this MTA and never holds the Rust worker's pending-request lock.
struct Reader {
  void* object;
  void (*reset)(void*);
  bool (*foreground)(const Target*);
  bool (*leased)(const Target*);
  bool (*read)(void*, const Target*, uint64_t, uint64_t, bool, void*);
};
enum class Field : uint8_t {
  kNormal, kPreceding, kCaretContext, kFollowing, kFirst, kSecond,
};
using Store = void (*)(void*, Field, const uint16_t*, std::size_t, bool, bool);
extern "C" {
void catj_capture_schedule(const Target*);
void catj_capture_discard(uint64_t session);
void catj_capture_run(const Reader*);
void catj_capture_merge(const Target*, uint32_t dpi, bool has_before,
                        bool has_after, void* context, Store);
}

Target MakeTarget(uint64_t session, int32_t revision,
                  const commands::CatjCaptureAnchor& anchor,
                  bool include_visible) {
  return {session, anchor.focus_window(), anchor.document_generation(),
          revision, anchor.process_id(), anchor.thread_id(),
          {anchor.caret_x(), anchor.caret_y()},
          anchor.has_caret_x() && anchor.has_caret_y(), include_visible};
}

void StoreField(void* output, Field field, const uint16_t* text,
                std::size_t length, bool left, bool right) {
  auto& context = *static_cast<commands::Context*>(output);
  const auto* bytes = length ? reinterpret_cast<const char*>(text) : "";
  const auto size = length * sizeof(uint16_t);
  switch (field) {
    case Field::kNormal:
      context.set_input_field_type(commands::Context::NORMAL);
      return;
    case Field::kPreceding:
      context.set_catj_preceding_utf16le(bytes, size);
      context.set_catj_left_clipped(left);
      return;
    case Field::kCaretContext:
      context.mutable_catj_caret_context()->set_version(1);
      return;
    case Field::kFollowing: {
      auto* data = context.mutable_catj_caret_context();
      data->set_following_utf16le(bytes, size);
      data->set_right_clipped(right);
      return;
    }
    case Field::kFirst:
    case Field::kSecond: {
      auto* data = context.mutable_catj_caret_context();
      auto* fragment = field == Field::kFirst ? data->mutable_nearby_first()
                                             : data->mutable_nearby_second();
      fragment->Clear();
      fragment->set_utf16le(bytes, size);
      fragment->set_left_clipped(left);
      fragment->set_right_clipped(right);
      return;
    }
  }
}

void RunWithCom() {
  wil::com_ptr_nothrow<IUIAutomation> automation;
  if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr,
                              CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation)))) return;
  if (auto timed = automation.try_query<IUIAutomation2>()) {
    timed->put_ConnectionTimeout(150);
    timed->put_TransactionTimeout(150);
  }
  CatjVisibleText reader(automation.get());
  const Reader callbacks = {
      &reader,
      [](void* self) { static_cast<CatjVisibleText*>(self)->Reset(); },
      [](const Target* target) { return CatjForegroundRoot(*target) != nullptr; },
      [](const Target* target) { return CatjHasLease(*target); },
      [](void* self, const Target* target, uint64_t generation,
         uint64_t epoch, bool new_target, void* result) {
        return static_cast<CatjVisibleText*>(self)->Capture(
            *target, generation, epoch, new_target, result);
      }};
  catj_capture_run(&callbacks);
}

void Run() {
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
  SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  RunWithCom();
  CoUninitialize();
}

}  // namespace

bool CatjHasLease(const CatjCaptureTarget& target) {
  if (!target.lease || target.lease > UINTPTR_MAX) return false;
  const HWND focus = reinterpret_cast<HWND>(static_cast<uintptr_t>(target.window));
  return reinterpret_cast<uintptr_t>(GetPropW(focus, kCatjCaptureLease)) == target.lease;
}

void ScheduleCatjCapture(uint64_t session, int32_t focus_revision,
                         const commands::CatjCaptureAnchor& anchor,
                         bool include_visible) {
  const auto target = MakeTarget(session, focus_revision, anchor, include_visible);
  if (!session || !target.lease || !CatjForegroundRoot(target)) return;
  // The server never joins a blocked accessibility provider on shutdown.
  static std::once_flag initialized;
  std::call_once(initialized, [] { std::thread(Run).detach(); });
  catj_capture_schedule(&target);
}

void DiscardCatjCapture(uint64_t session) {
  catj_capture_discard(session);
}

void MergeCatjCapture(uint64_t session, int32_t focus_revision,
                      bool include_visible, commands::Context& context) {
  if (context.catj_private_input() ||
      (context.has_input_field_type() &&
       context.input_field_type() != commands::Context::NORMAL)) return;
  const auto target = MakeTarget(session, focus_revision,
                                 context.catj_capture_anchor(), include_visible);
  const HWND root = CatjForegroundRoot(target);
  if (!root || !CatjHasLease(target)) return;
  catj_capture_merge(&target, target.has_caret ? GetDpiForWindow(root) : 0,
                     context.has_catj_preceding_utf16le(),
                     context.catj_caret_context().has_following_utf16le(),
                     &context, StoreField);
}

}  // namespace mozc::win32
