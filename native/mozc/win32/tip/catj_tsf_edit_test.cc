// Run a real TSF document on an isolated STA. No registered IME, foreground
// window, keyboard input, user text or user profile is needed.
#include <windows.h>
#include <msctf.h>
#include <wil/com.h>
#include <wrl.h>

#include <memory>
#include <thread>
#include <utility>

#include "testing/gunit.h"
#include "win32/tip/tip_surrounding_text.h"
#include "win32/tip/tip_text_service.h"
#include "win32/tip/tip_thread_context.h"

namespace mozc::win32::tsf {
namespace {
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Classic = Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>;

// Borrowed by the edit callback only. Keep retired state alive so that a
// stale write is observable without dereferencing freed memory in the test.
class EditService final : public TipTextService {
 public:
  TipThreadContext state;
  TipThreadContext* current = &state;
  ITfThreadMgr* manager = nullptr;
  TfClientId client = TF_CLIENTID_NULL;

  TfClientId GetClientID() const override { return client; }
  ITfThreadMgr* GetThreadManager() const override { return manager; }
  TipThreadContext* GetThreadContext() override { return current; }
  TipPrivateContext* GetPrivateContext(ITfContext*) override { return nullptr; }
  void PostUIUpdateMessage() override {}
  TfGuidAtom input_attribute() const override { return 0; }
  TfGuidAtom converted_attribute() const override { return 0; }
  HWND renderer_callback_window_handle() const override { return nullptr; }
  wil::com_ptr_nothrow<ITfCompositionSink> CreateCompositionSink(ITfContext*) override {
    return nullptr;
  }
  void UpdateLangbar(bool, uint32_t) override {}
  bool IsLangbarInitialized() const override { return false; }
  STDMETHOD(QueryInterface)(REFIID iid, void** out) override {
    *out = iid == IID_IUnknown ? static_cast<IUnknown*>(this) : nullptr;
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHOD_(ULONG, AddRef)() override { return 2; }
  STDMETHOD_(ULONG, Release)() override { return 1; }
};

enum class Interrupt { kNone, kMove, kReturn, kDeactivate, kReactivate, kScope };

// Forward the actual TSF record, interposing one synchronous host action
// while the edit handler is querying the selection.
class Edit final : public RuntimeClass<Classic, ITfTextEditSink, ITfEditSession,
                                       ITfEditRecord> {
 public:
  EditService* service = nullptr;
  ITfDocumentMgr* original = nullptr;
  ITfDocumentMgr* other = nullptr;
  ITfContext* context = nullptr;
  ITfEditRecord* record = nullptr;
  Interrupt interrupt = Interrupt::kNone;
  bool insert = false;
  int completed = 0;
  int interruptions = 0;

  STDMETHOD(DoEditSession)(TfEditCookie cookie) override {
    ComPtr<ITfRange> range;
    HRESULT hr = context->GetStart(cookie, &range);
    if (FAILED(hr)) return hr;
    if (insert) {
      hr = range->SetText(cookie, 0, L"ねこ", 2);
      if (FAILED(hr)) return hr;
    }
    hr = range->Collapse(cookie, insert ? TF_ANCHOR_END : TF_ANCHOR_START);
    if (FAILED(hr)) return hr;
    TF_SELECTION selection{range.Get(), {TF_AE_END, FALSE}};
    return context->SetSelection(cookie, 1, &selection);
  }

  STDMETHOD(OnEndEdit)(ITfContext* field, TfEditCookie cookie,
                       ITfEditRecord* changes) override {
    record = changes;
    TipSurroundingText::NoteCatjDocumentEdit(
        service, field, cookie, interrupt == Interrupt::kNone ? changes : this);
    record = nullptr;
    ++completed;
    return S_OK;
  }

  STDMETHOD(GetSelectionStatus)(BOOL* changed) override {
    const HRESULT hr = record->GetSelectionStatus(changed);
    if (interrupt == Interrupt::kScope) return hr;
    const auto action = std::exchange(interrupt, Interrupt::kNone);
    if (action == Interrupt::kNone) return hr;
    ++interruptions;
    if (action == Interrupt::kDeactivate) {
      service->current = nullptr;
    } else if (action == Interrupt::kReactivate) {
      std::destroy_at(&service->state);
      std::construct_at(&service->state);
    } else {
      EXPECT_EQ(service->manager->SetFocus(other), S_OK);
      EXPECT_FALSE(TipSurroundingText::IsFocusedContext(service, context));
      if (action == Interrupt::kReturn) {
        // Same pointer after a round trip. TSF focus callbacks invalidate
        // state even when the original document becomes current again.
        service->state.IncrementFocusRevision();
        EXPECT_EQ(service->manager->SetFocus(original), S_OK);
        EXPECT_TRUE(TipSurroundingText::IsFocusedContext(service, context));
      }
    }
    return hr;
  }

  STDMETHOD(GetTextAndPropertyUpdates)(DWORD flags, const GUID** properties,
                                       ULONG count, IEnumTfRanges** out) override {
    if (interrupt == Interrupt::kScope) {
      interrupt = Interrupt::kNone;
      ++interruptions;
      EXPECT_EQ(service->manager->SetFocus(other), S_OK);
    }
    return record->GetTextAndPropertyUpdates(flags, properties, count, out);
  }
};

void RunEdits(Interrupt interrupt) {
  EditService service;
  ComPtr<ITfThreadMgrEx> manager;
  ASSERT_EQ(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                             IID_PPV_ARGS(&manager)), S_OK);
  ASSERT_EQ(manager->ActivateEx(&service.client, TF_TMAE_NOACTIVATETIP |
                               TF_TMAE_NOACTIVATEKEYBOARDLAYOUT), S_OK);
  service.manager = manager.Get();
  ComPtr<ITfClientId> ids;
  ASSERT_EQ(manager.As(&ids), S_OK);
  GUID guid;
  ASSERT_EQ(CoCreateGuid(&guid), S_OK);
  TfClientId external;
  ASSERT_EQ(ids->GetClientId(guid, &external), S_OK);
  ASSERT_NE(external, service.client);

  ComPtr<ITfDocumentMgr> docs[2];
  ComPtr<ITfContext> fields[2];
  for (int i = 0; i < 2; ++i) {
    ASSERT_EQ(manager->CreateDocumentMgr(&docs[i]), S_OK);
    TfEditCookie cookie;
    ASSERT_EQ(docs[i]->CreateContext(service.client, 0, nullptr, &fields[i],
                                     &cookie), S_OK);
    ASSERT_EQ(docs[i]->Push(fields[i].Get()), S_OK);
  }
  ASSERT_EQ(manager->SetFocus(docs[0].Get()), S_OK);
  auto edit = Make<Edit>();
  edit->service = &service;
  edit->original = docs[0].Get();
  edit->other = docs[1].Get();
  edit->context = fields[0].Get();
  ComPtr<ITfSource> source;
  ASSERT_EQ(fields[0].As(&source), S_OK);
  DWORD sink;
  ASSERT_EQ(source->AdviseSink(IID_ITfTextEditSink,
                              static_cast<ITfTextEditSink*>(edit.Get()), &sink), S_OK);
  const auto run = [&](TfClientId writer, bool insert) {
    edit->insert = insert;
    HRESULT done = E_FAIL;
    const int before = edit->completed;
    ASSERT_EQ(fields[0]->RequestEditSession(writer, edit.Get(),
                                           TF_ES_SYNC | TF_ES_READWRITE, &done), S_OK);
    ASSERT_EQ(done, S_OK);
    ASSERT_EQ(edit->completed, before + 1);
  };
  run(service.client, true);
  EXPECT_EQ(service.state.GetCatjDocumentRevision(), 0);
  edit->interrupt = interrupt;
  run(external, false);
  if (interrupt == Interrupt::kNone) {
    EXPECT_EQ(service.state.GetCatjDocumentRevision(), 1);
    run(external, true);
    EXPECT_EQ(service.state.GetCatjDocumentRevision(), 2);
    EXPECT_EQ(service.state.GetFocusRevision(), 0);
  } else {
    EXPECT_EQ(edit->interruptions, 1);
    EXPECT_EQ(service.state.GetCatjDocumentRevision(), 0);
  }
  EXPECT_EQ(source->UnadviseSink(sink), S_OK);
  EXPECT_EQ(manager->SetFocus(nullptr), S_OK);
  for (auto& doc : docs) EXPECT_EQ(doc->Pop(TF_POPF_ALL), S_OK);
  EXPECT_EQ(manager->Deactivate(), S_OK);
}

void CheckEdit(Interrupt interrupt) {
  std::thread([interrupt] {
    ASSERT_EQ(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED), S_OK);
    RunEdits(interrupt);
    CoUninitialize();
  }).join();
}

TEST(CatjWindowsEditTest, DistinguishesOwnWritesFromExternalSelectionAndText) {
  CheckEdit(Interrupt::kNone);
}
TEST(CatjWindowsEditTest, DoesNotApplyOldEditAfterDocumentSwitch) {
  CheckEdit(Interrupt::kMove);
}
TEST(CatjWindowsEditTest, DoesNotApplyOldEditAfterFocusRoundTrip) {
  CheckEdit(Interrupt::kReturn);
}
TEST(CatjWindowsEditTest, DoesNotWriteToRetiredThread) {
  CheckEdit(Interrupt::kDeactivate);
}
TEST(CatjWindowsEditTest, DoesNotWriteToNewThreadAtSameAddress) {
  CheckEdit(Interrupt::kReactivate);
}
TEST(CatjWindowsEditTest, RechecksFocusAfterScopeQuery) {
  CheckEdit(Interrupt::kScope);
}
}  // namespace
}  // namespace mozc::win32::tsf
