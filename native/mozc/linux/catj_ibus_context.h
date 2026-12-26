#ifndef MOZC_UNIX_IBUS_CATJ_IBUS_CONTEXT_H_
#define MOZC_UNIX_IBUS_CATJ_IBUS_CONTEXT_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "protocol/commands.pb.h"

namespace mozc::ibus {

struct RustIbusContext;

// One Rust context per engine. The IBus thread owns the handle exclusively.
class CatjIbusContext {
 public:
  CatjIbusContext();
  ~CatjIbusContext();
  CatjIbusContext(const CatjIbusContext&) = delete;
  CatjIbusContext& operator=(const CatjIbusContext&) = delete;

  void Reset();
  bool SetField(bool private_input, bool can_read);
  bool is_private() const;
  bool can_read() const;
  commands::Context Snapshot(bool conversion = true) const;
  void Expect(const commands::Output& output);
  std::optional<commands::Context> Update(std::string_view text,
                                          uint32_t cursor, uint32_t anchor);

 private:
  RustIbusContext* const context_;
};

}  // namespace mozc::ibus
#endif
