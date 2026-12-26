#include "unix/ibus/catj_ibus_context.h"

#include <string>

#include "testing/gunit.h"

namespace mozc::ibus {
namespace {

commands::Output Commit() {
  commands::Output output;
  output.set_catj_allow_context_commit(true);
  output.set_catj_correction_commit_id(41);
  output.mutable_result()->set_value("箸");
  return output;
}

TEST(CatjIbusTest, ClipsAtScalarBoundariesAndEncodesLittleEndian) {
  CatjIbusContext field;
  field.SetField(false, true);
  field.Update("😀橋箸", 2, 2);
  EXPECT_FALSE(field.Snapshot(false).has_catj_caret_context());
  auto snapshot = field.Snapshot();
  EXPECT_EQ(snapshot.catj_preceding_utf16le(), std::string("\x3d\xd8\x00\xde\x4b\x6a", 6));
  EXPECT_EQ(snapshot.catj_caret_context().following_utf16le(), "\xb8\x7b");
  EXPECT_FALSE(snapshot.catj_left_clipped());
  field.Update("😀" + std::string(1534, 'x') + "😀", 1024, 1024);
  snapshot = field.Snapshot();
  EXPECT_EQ(snapshot.catj_preceding_utf16le().size(), 2046);
  EXPECT_TRUE(snapshot.catj_left_clipped());
  EXPECT_EQ(snapshot.catj_caret_context().following_utf16le().size(), 1022);
  EXPECT_TRUE(snapshot.catj_caret_context().right_clipped());
}

TEST(CatjIbusTest, RetypeRequiresAnUnbrokenDeletionOfTheConfirmedSuffix) {
  CatjIbusContext field;
  field.SetField(false, true);
  field.Update("前。", 1, 1);
  auto original = Commit();
  original.mutable_result()->set_value("😀橋");
  field.Expect(original);
  ASSERT_TRUE(field.Update("前😀橋。", 3, 3));
  field.Update("前😀。", 2, 2);
  auto next = Commit();
  next.set_catj_correction_commit_id(42);
  field.Expect(next);
  auto ack = field.Update("前😀箸。", 3, 3);
  ASSERT_TRUE(ack);
  EXPECT_EQ(ack->catj_replaced_commit_id(), 41);
  EXPECT_EQ(ack->catj_replaced_offset_utf16(), 2);
  field.Update("前😀箸。", 2, 2);  // Cursor movement, not deletion.
  field.Update("前😀。", 2, 2);
  field.Expect(Commit());
  ack = field.Update("前😀箸。", 3, 3);
  ASSERT_TRUE(ack);
  EXPECT_FALSE(ack->has_catj_replaced_commit_id());
}

TEST(CatjIbusTest, LearnsOnceOnlyAfterMatchingSurroundingText) {
  CatjIbusContext field;
  field.SetField(false, true);
  field.Update("次は。", 2, 2);
  field.Expect(Commit());
  EXPECT_FALSE(field.Snapshot().has_catj_preceding_utf16le());
  auto ack = field.Update("次は箸。", 3, 3);
  ASSERT_TRUE(ack);
  EXPECT_EQ(ack->catj_confirmed_text(), "箸");
  EXPECT_EQ(ack->catj_correction_commit_id(), 41);
  EXPECT_TRUE(ack->catj_history_starts_new_run());
  EXPECT_FALSE(field.Update("次は箸。", 3, 3));
  field.Expect(Commit());
  ack = field.Update("次は箸箸。", 4, 4);
  ASSERT_TRUE(ack);
  EXPECT_FALSE(ack->catj_history_starts_new_run());
  field.Expect(Commit());
  EXPECT_FALSE(field.Update("次は箸箸箸？", 5, 5));
  EXPECT_FALSE(field.Update("次は箸箸箸。", 5, 5));
}

TEST(CatjIbusTest, PrivateFieldsResetAndInvalidOffsetsDiscardPendingText) {
  CatjIbusContext field;
  EXPECT_TRUE(field.Snapshot().catj_private_input());
  field.SetField(false, true);
  field.Update("", 0, 0);
  const auto old = field.Snapshot().revision();
  field.Expect(Commit());
  field.SetField(true, true);
  EXPECT_FALSE(field.Update("箸", 1, 1));
  EXPECT_TRUE(field.Snapshot().catj_private_input());
  EXPECT_FALSE(field.Snapshot().has_catj_preceding_utf16le());
  field.SetField(false, true);
  EXPECT_NE(field.Snapshot().revision(), old);
  EXPECT_FALSE(field.Update("箸", 1, 1));
  field.Expect(Commit());
  field.Reset();
  field.SetField(false, true);
  EXPECT_FALSE(field.Update("箸箸", 2, 2));
  field.Update("箸", 2, 2);
  EXPECT_FALSE(field.Snapshot().has_catj_preceding_utf16le());
  field.Update("箸", 1, 0);
  EXPECT_FALSE(field.Snapshot().has_catj_caret_context());
  field.Update("\x80", 1, 1);
  EXPECT_FALSE(field.Snapshot().has_catj_caret_context());
  field.SetField(false, false);
  field.Update("箸", 1, 1);
  EXPECT_FALSE(field.Snapshot().has_catj_preceding_utf16le());
}

}  // namespace
}  // namespace mozc::ibus
