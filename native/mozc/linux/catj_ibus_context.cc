#include "unix/ibus/catj_ibus_context.h"

#include "catj/catj_rust.h"

namespace mozc::ibus {
namespace {

using catj::rust::Bytes;

// Borrowed only during the callback. Mirrors rust/src/linux/ibus.rs.
struct SnapshotView {
  uint32_t revision, document;
  bool private_input, available, left_clipped, right_clipped;
  Bytes before, after;
};
struct Confirmation {
  uint32_t revision, document;
  uint64_t id, replaced;
  uint32_t offset;
  bool new_run;
  Bytes text;
};

extern "C" {
RustIbusContext* catj_ibus_new();
void catj_ibus_drop(RustIbusContext*);
void catj_ibus_reset(RustIbusContext*);
bool catj_ibus_field(RustIbusContext*, bool, bool);
bool catj_ibus_private(const RustIbusContext*);
bool catj_ibus_readable(const RustIbusContext*);
void catj_ibus_expect(RustIbusContext*, uint64_t, Bytes);
void catj_ibus_snapshot(const RustIbusContext*, bool, void*,
                        void (*)(void*, const SnapshotView*) noexcept);
void catj_ibus_update(RustIbusContext*, Bytes, uint32_t, uint32_t, void*,
                      void (*)(void*, const Confirmation*) noexcept);
}

}  // namespace

CatjIbusContext::CatjIbusContext() : context_(catj_ibus_new()) {}
CatjIbusContext::~CatjIbusContext() { catj_ibus_drop(context_); }

void CatjIbusContext::Reset() {
  if (context_) catj_ibus_reset(context_);
}

bool CatjIbusContext::SetField(bool private_input, bool can_read) {
  return context_ && catj_ibus_field(context_, private_input, can_read);
}

bool CatjIbusContext::is_private() const {
  return !context_ || catj_ibus_private(context_);
}

bool CatjIbusContext::can_read() const {
  return context_ && catj_ibus_readable(context_);
}

commands::Context CatjIbusContext::Snapshot(bool conversion) const {
  commands::Context field;
  field.set_catj_private_input(true);
  if (context_) {
    catj_ibus_snapshot(context_, conversion, &field,
        [](void* out, const SnapshotView* view) noexcept {
          auto& field = *static_cast<commands::Context*>(out);
          field.set_revision(view->revision);
          field.set_catj_document_revision(view->document);
          field.set_catj_private_input(view->private_input);
          if (!view->private_input) field.set_input_field_type(commands::Context::NORMAL);
          if (!view->available) return;
          field.set_catj_preview_requested(true);
          field.set_catj_preceding_utf16le(view->before.str());
          field.set_catj_left_clipped(view->left_clipped);
          auto* caret = field.mutable_catj_caret_context();
          caret->set_version(1);
          caret->set_following_utf16le(view->after.str());
          caret->set_right_clipped(view->right_clipped);
        });
  }
  return field;
}

void CatjIbusContext::Expect(const commands::Output& output) {
  if (!context_) return;
  const bool inserted = output.catj_allow_context_commit() &&
      !output.has_deletion_range() && output.result().cursor_offset() == 0;
  catj_ibus_expect(context_, inserted ? output.catj_correction_commit_id() : 0,
                   Bytes(output.result().value()));
}

std::optional<commands::Context> CatjIbusContext::Update(
    std::string_view text, uint32_t cursor, uint32_t anchor) {
  std::optional<commands::Context> confirmed;
  if (context_) {
    catj_ibus_update(context_, Bytes(text), cursor, anchor, &confirmed,
        [](void* out, const Confirmation* view) noexcept {
          auto& ack = static_cast<std::optional<commands::Context>*>(out)->emplace();
          ack.set_revision(view->revision);
          ack.set_catj_document_revision(view->document);
          ack.set_catj_private_input(false);
          ack.set_input_field_type(commands::Context::NORMAL);
          ack.set_catj_correction_commit_id(view->id);
          if (view->replaced) {
            ack.set_catj_replaced_commit_id(view->replaced);
            ack.set_catj_replaced_offset_utf16(view->offset);
          }
          ack.set_catj_confirmed_text(view->text.str());
          ack.set_catj_history_starts_new_run(view->new_run);
        });
  }
  return confirmed;
}

}  // namespace mozc::ibus
