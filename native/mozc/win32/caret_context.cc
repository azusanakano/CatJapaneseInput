#include "win32/catj/caret_context.h"

#include <windows.h>
#include <uiautomationclient.h>
#include <wil/com.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "win32/catj/capture_lease.h"
#include "win32/catj/visible_text.h"

namespace mozc::win32 {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Request {
  uint64_t session;
  int32_t focus_revision;
  commands::CatjCaptureAnchor anchor;
  bool include_visible;
  uint64_t generation;
  Clock::time_point created;
};

bool Matches(const Request& request, uint64_t session, int32_t focus_revision,
             const commands::CatjCaptureAnchor& anchor, bool include_visible) {
  return request.session == session && request.focus_revision == focus_revision &&
         request.include_visible == include_visible &&
         request.anchor.focus_window() == anchor.focus_window() &&
         request.anchor.thread_id() == anchor.thread_id() &&
         request.anchor.process_id() == anchor.process_id() &&
         request.anchor.document_generation() == anchor.document_generation();
}

bool HasLease(const commands::CatjCaptureAnchor& anchor) {
  const uint64_t lease = anchor.document_generation();
  if (!lease || lease > UINTPTR_MAX) return false;
  const HWND focus = reinterpret_cast<HWND>(static_cast<uintptr_t>(anchor.focus_window()));
  return reinterpret_cast<uintptr_t>(GetPropW(focus, kCatjCaptureLease)) == lease;
}

struct Snapshot {
  CatjCaptureResult captured;
  Clock::time_point expiry;
  uint64_t events;
};

class Worker {
 public:
  Worker() {
    // The worker belongs to the converter process for its entire lifetime.
    // No foreground thread joins a blocked accessibility provider.
    std::thread([this] { Run(); }).detach();
  }

  void Schedule(uint64_t session, int32_t focus_revision,
                const commands::CatjCaptureAnchor& anchor, bool include_visible) {
    const std::lock_guard lock(mutex_);
    if (pending_ && Matches(*pending_, session, focus_revision, anchor,
                            include_visible)) {
      pending_->anchor = anchor;
      return;
    }
    ready_.reset();
    pending_ = Request{session, focus_revision, anchor, include_visible,
                       generation_.fetch_add(1) + 1, Clock::now()};
    wake_.notify_one();
  }

  void Discard(uint64_t session) {
    const std::lock_guard lock(mutex_);
    if (!pending_ || (session != 0 && pending_->session != session)) return;
    ++generation_;
    pending_.reset();
    ready_.reset();
    wake_.notify_one();
  }

  void Merge(uint64_t session, int32_t focus_revision, bool include_visible,
             commands::Context& context) {
    const auto& anchor = context.catj_capture_anchor();
    const HWND root = CatjForegroundRoot(anchor);
    if (!root || !HasLease(anchor)) return;
    const std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock || !pending_ || !ready_ ||
        !Matches(*pending_, session, focus_revision, anchor, include_visible) ||
        Clock::now() >= ready_->expiry || ready_->events != events_->load()) {
      return;
    }
    if (const auto point = ready_->captured.caret;
        point && anchor.has_caret_x() && anchor.has_caret_y()) {
      const auto dpi = GetDpiForWindow(root);
      if (std::abs(static_cast<long long>(point->x) - anchor.caret_x()) >
              MulDiv(56, dpi, 96) ||
          std::abs(static_cast<long long>(point->y) - anchor.caret_y()) >
              MulDiv(20, dpi, 96)) {
        return;
      }
    }
    const auto& source = ready_->captured.text;
    context.set_input_field_type(commands::Context::NORMAL);
    if (source.has_catj_preceding_utf16le() && !context.has_catj_preceding_utf16le()) {
      context.set_catj_preceding_utf16le(source.catj_preceding_utf16le());
      context.set_catj_left_clipped(source.catj_left_clipped());
    }
    if (!source.has_catj_caret_context()) return;
    const auto& captured = source.catj_caret_context();
    auto* data = context.mutable_catj_caret_context();
    data->set_version(1);
    if (!data->has_following_utf16le() && captured.has_following_utf16le()) {
      data->set_following_utf16le(captured.following_utf16le());
      data->set_right_clipped(captured.right_clipped());
    }
    if (include_visible && captured.has_nearby_first()) {
      *data->mutable_nearby_first() = captured.nearby_first();
      if (captured.has_nearby_second()) {
        *data->mutable_nearby_second() = captured.nearby_second();
      }
    }
  }

 private:
  void Run() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    RunWithCom();
    CoUninitialize();
  }

  void RunWithCom() {
    wil::com_ptr_nothrow<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr,
                                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation)))) return;
    if (auto timed = automation.try_query<IUIAutomation2>()) {
      timed->put_ConnectionTimeout(150);
      timed->put_TransactionTimeout(150);
    }
    CatjVisibleText reader(automation.get(), events_);
    uint64_t last_target = 0;
    uint64_t last_active_lease = 0;
    auto next = Clock::time_point::min();
    std::unique_lock lock(mutex_);
    for (;;) {
      if (!pending_) {
        lock.unlock();
        reader.Reset();
        lock.lock();
        wake_.wait(lock, [&] { return pending_.has_value(); });
      }
      if (pending_->generation == last_target && next > Clock::now()) {
        wake_.wait_until(lock, next);
        continue;
      }
      const auto request = *pending_;
      const auto epoch = events_->load();
      const auto started = Clock::now();
      lock.unlock();
      const auto is_current = [&] {
        return generation_.load() == request.generation;
      };
      if (!CatjForegroundRoot(request.anchor) || !HasLease(request.anchor)) {
        lock.lock();
        if (pending_ && is_current()) {
          ready_.reset();
          // The first key may reach the server before TSF applies its preedit.
          // Once active, a revoked lease ends the request immediately.
          if (last_active_lease != request.generation &&
              Clock::now() < request.created + 240ms &&
              CatjForegroundRoot(request.anchor)) {
            wake_.wait_for(lock, 30ms);
            continue;
          }
          pending_.reset();
        }
        continue;
      }
      last_active_lease = request.generation;
      const auto current = [&] { return is_current() && HasLease(request.anchor); };
      auto result = reader.Capture(request.anchor, request.include_visible,
                                   last_target != request.generation, current);
      last_target = request.generation;
      next = Clock::now() + (result ? 225ms : 120ms);
      lock.lock();
      if (!pending_ || !is_current()) continue;
      if (result && current() && epoch == events_->load()) {
        ready_ = Snapshot{std::move(*result), started + 1s, epoch};
      } else {
        ready_.reset();
      }
    }
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::optional<Request> pending_;
  std::optional<Snapshot> ready_;
  std::atomic<uint64_t> generation_ = 0;
  std::shared_ptr<std::atomic<uint64_t>> events_ =
      std::make_shared<std::atomic<uint64_t>>(0);
};

std::atomic<Worker*> worker = nullptr;

}  // namespace

void ScheduleCatjCapture(uint64_t session, int32_t focus_revision,
                         const commands::CatjCaptureAnchor& anchor,
                         bool include_visible) {
  if (!session || !anchor.document_generation() || !CatjForegroundRoot(anchor)) return;
  static Worker* const instance = new Worker;
  worker.store(instance);
  instance->Schedule(session, focus_revision, anchor, include_visible);
}

void DiscardCatjCapture(uint64_t session) {
  if (const auto instance = worker.load()) instance->Discard(session);
}

void MergeCatjCapture(uint64_t session, int32_t focus_revision,
                      bool include_visible, commands::Context& context) {
  if (const auto instance = worker.load()) {
    instance->Merge(session, focus_revision, include_visible, context);
  }
}

}  // namespace mozc::win32
