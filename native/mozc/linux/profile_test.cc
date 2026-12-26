#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "testing/gunit.h"
#include "win32/catj/efficiency_log.h"
#include "win32/catj/input_history.h"

namespace mozc::win32 {
namespace {

TEST(CatjProfileTest, DisabledByDefaultAndOldSamplesCannotRestoreClearedCounts) {
  const auto path = std::filesystem::path(testing::TempDir()) / "test-history";
  CatjEfficiencyLog settings(path);
  CatjEfficiencyLog server(path);
  CatjEfficiencyLog::Days days{};
  bool enabled = true;
  ASSERT_TRUE(settings.Read(days, &enabled));
  EXPECT_FALSE(enabled);
  EXPECT_FALSE(std::filesystem::exists(path.string() + ".efficiency"));
  ASSERT_TRUE(settings.SetEnabled(true));
  const auto epoch = server.Epoch();
  ASSERT_NE(epoch, 0);
  const catj::EfficiencySample sample{.epoch = epoch, .keys = 8, .characters = 3,
                                      .converted = true, .initial = true};
  server.Record(sample, 20261226);
  ASSERT_TRUE(settings.Read(days, &enabled));
  EXPECT_TRUE(enabled);
  EXPECT_EQ(days.front().keys, 8);
  EXPECT_EQ(days.front().characters, 3);
  EXPECT_EQ(days.front().initial, 1);
  CatjEfficiencyLog::Day total{};
  total.AddCounts(days.front());
  total.AddCounts(days.front());
  EXPECT_EQ(total.commits, 2);
  EXPECT_EQ(total.characters, 6);
  EXPECT_EQ(total.date, 0);
  ASSERT_TRUE(settings.Reset());
  server.Record(sample, 20261226);
  ASSERT_TRUE(settings.Read(days));
  EXPECT_EQ(days, CatjEfficiencyLog::Days{});
  ASSERT_TRUE(settings.SetEnabled(false));
  EXPECT_EQ(server.Epoch(), 0);
}

TEST(CatjProfileTest, NeverWritesPlaintextOrReplacesAnUnknownFormat) {
  const auto path = std::filesystem::path(testing::TempDir()) / "test-unavailable";
  ASSERT_EQ(setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/dev/null", 1), 0);
  {
    CatjInputHistory profile(path);
    EXPECT_TRUE(profile.Append("日本語", true));
  }  // Destruction joins the writer.
  EXPECT_FALSE(std::filesystem::exists(path));
  const std::string unknown(128, 'X');
  std::ofstream(path) << unknown;
  {
    CatjInputHistory profile(path);
    EXPECT_TRUE(profile.Append("履歴", true));
  }
  std::string actual;
  std::ifstream(path) >> actual;
  EXPECT_EQ(actual, unknown);
  CatjInputHistory profile(path);
  EXPECT_TRUE(profile.Clear());
  EXPECT_FALSE(std::filesystem::exists(path));
}

}  // namespace
}  // namespace mozc::win32
