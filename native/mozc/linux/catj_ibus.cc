#include "unix/ibus/mozc_engine.h"

#include "client/client_interface.h"
#include "unix/ibus/ibus_header.h"

namespace mozc::ibus {

void MozcEngine::RefreshCatjField(IbusEngineWrapper* engine) {
  uint purpose = IBUS_INPUT_PURPOSE_PASSWORD;
  uint hints = 0;
  engine->GetContentType(&purpose, &hints);
  const bool ordinary = focused_ == engine->GetEngine() &&
      (purpose == IBUS_INPUT_PURPOSE_FREE_FORM || purpose == IBUS_INPUT_PURPOSE_NAME) &&
      !(hints & IBUS_INPUT_HINT_PRIVATE);
  if (catj_.SetField(!ordinary, context_enabled_ &&
                     engine->CheckCapabilities(IBUS_CAP_SURROUNDING_TEXT))) {
    engine->EnableSurroundingText();
  }
}

void MozcEngine::SurroundingTextChanged(IbusEngineWrapper* engine, IBusText* text,
                                        uint cursor, uint anchor) {
  if (focused_ != engine->GetEngine()) return;
  RefreshCatjField(engine);
  if (!catj_.can_read()) return;
  const char* value = text ? ibus_text_get_text(text) : nullptr;
  if (!value) {
    catj_.Reset();
    return;
  }
  auto ack = catj_.Update(value, cursor, anchor);
  if (!ack) return;
  commands::SessionCommand command;
  command.set_type(commands::SessionCommand::CATJ_RECORD_CONFIRMED_TEXT);
  commands::Output ignored;
  client_->SendCommandWithContext(command, *ack, &ignored);
}

}  // namespace mozc::ibus
