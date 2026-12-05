#include "win32/catj/input_history.h"

#include <windows.h>

#include <wil/resource.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>

#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc::win32 {
namespace {

using namespace std::chrono_literals;

class CatjInputHistoryTest : public ::testing::Test {
 protected:
  const TempDirectory dir_ = mozc::testing::MakeTempDirectoryOrDie();
  const std::filesystem::path path_ =
      std::filesystem::path(
          std::u8string(dir_.path().begin(), dir_.path().end())) /
      L"history.bin";
};

void ExpectRestored(CatjInputHistory& history, std::string_view expected) {
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (history.Snapshot() != expected &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(10ms);
  }
  EXPECT_EQ(history.Snapshot(), expected);
}

TEST_F(CatjInputHistoryTest, KeepsAtMost1023ScalarsAcrossAppends) {
  CatjInputHistory history(path_);
  std::string cjk;
  for (int i = 0; i < 1023; ++i) {
    cjk += "猫";
  }
  history.Append(cjk, true);
  EXPECT_EQ(history.Snapshot(), cjk);

  history.Append("𠮷😀", false);
  EXPECT_EQ(history.Snapshot(), cjk.substr(6) + "𠮷😀");

  history.Append("終" + cjk + "𠮷", true);
  EXPECT_EQ(history.Snapshot(), cjk.substr(3) + "𠮷");
}

TEST_F(CatjInputHistoryTest, RestoresInOrderAndSeparatesDiscontinuousRuns) {
  {
    CatjInputHistory history(path_);
    history.Append("変換した文章𠮷", true);
    history.Append("です。", false);
  }

  std::ifstream file(path_, std::ios::binary);
  ASSERT_TRUE(file.is_open());
  const std::string ciphertext((std::istreambuf_iterator<char>(file)), {});
  ASSERT_FALSE(ciphertext.empty());
  EXPECT_EQ(ciphertext.find("変換した文章𠮷"), std::string::npos);
  file.close();

  CatjInputHistory history(path_);
  history.Append("次の入力", true);
  history.Append("です。", false);
  ExpectRestored(history, "変換した文章𠮷です。\n次の入力です。");
}

TEST_F(CatjInputHistoryTest, IgnoresInvalidUtf8AndTamperedFiles) {
  {
    CatjInputHistory history(path_);
    history.Append("保存した入力", true);
    history.Append("\xF0\x9F", true);
    EXPECT_EQ(history.Snapshot(), "保存した入力");
  }
  {
    std::fstream file(path_, std::ios::in | std::ios::out | std::ios::binary);
    ASSERT_TRUE(file.is_open());
    file.seekg(-1, std::ios::end);
    const int last_byte = file.get();
    ASSERT_NE(last_byte, std::char_traits<char>::eof());
    file.seekp(-1, std::ios::end);
    file.put(static_cast<char>(last_byte ^ 0x01));
    ASSERT_TRUE(file.good());
  }
  {
    CatjInputHistory history(path_);
    history.Append("新しい入力", true);
  }
  CatjInputHistory history(path_);
  ExpectRestored(history, "新しい入力");
}

TEST_F(CatjInputHistoryTest, ClearDiscardsPendingAndRestoredHistory) {
  {
    CatjInputHistory history(path_);
    history.Append("前回の入力", false);
  }
  {
    CatjInputHistory history(path_);
    history.Append("今回の入力", true);
    EXPECT_TRUE(history.Clear());
    EXPECT_TRUE(history.Snapshot().empty());
    EXPECT_FALSE(std::filesystem::exists(path_));
    history.Append("消去後の入力", true);
  }
  CatjInputHistory history(path_);
  ExpectRestored(history, "消去後の入力");
}

TEST_F(CatjInputHistoryTest, ClearPreventsRestoreWhenTheFileIsLocked) {
  {
    CatjInputHistory history(path_);
    history.Append("消去する入力", true);
  }
  {
    const wil::unique_hfile file(CreateFileW(path_.c_str(), GENERIC_READ,
                                           FILE_SHARE_READ, nullptr,
                                           OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(file);
    CatjInputHistory history(path_);
    EXPECT_FALSE(history.Clear());
    EXPECT_TRUE(history.Snapshot().empty());
    EXPECT_TRUE(std::filesystem::exists(path_));
  }
  {
    CatjInputHistory history(path_);
    history.Append("消去後の入力", true);
  }
  CatjInputHistory history(path_);
  ExpectRestored(history, "消去後の入力");
}

TEST_F(CatjInputHistoryTest, RemovesTheTemporaryFileLeftByAnInterruptedWrite) {
  std::filesystem::path temporary = path_;
  temporary += L".tmp";
  ASSERT_TRUE(std::ofstream(temporary, std::ios::binary).put('x').good());
  { CatjInputHistory history(path_); }
  EXPECT_FALSE(std::filesystem::exists(temporary));
}

}  // namespace
}  // namespace mozc::win32
