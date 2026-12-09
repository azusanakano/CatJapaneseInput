#include "win32/catj/input_history.h"

#include <windows.h>

#include <compressapi.h>
#include <dpapi.h>
#include <wil/resource.h>

#include <algorithm>
#include <array>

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

void WriteVersionOneHistory(const std::filesystem::path& path) {
  constexpr std::string_view format = "CatjInputHistory1";
  constexpr std::string_view text = "以前の入力";
  std::array<BYTE, 1024> payload;
  std::copy(format.begin(), format.end(), payload.begin());
  COMPRESSOR_HANDLE compressor;
  ASSERT_TRUE(CreateCompressor(COMPRESS_ALGORITHM_XPRESS, nullptr,
                               &compressor));
  SIZE_T size = 0;
  const bool compressed = Compress(compressor, text.data(), text.size(),
                                   payload.data() + format.size(),
                                   payload.size() - format.size(), &size);
  CloseCompressor(compressor);
  ASSERT_TRUE(compressed);
  DATA_BLOB plain = {static_cast<DWORD>(format.size() + size), payload.data()};
  DATA_BLOB encrypted = {};
  ASSERT_TRUE(CryptProtectData(&plain, nullptr, nullptr, nullptr, nullptr,
                               CRYPTPROTECT_UI_FORBIDDEN, &encrypted));
  const wil::unique_hlocal_ptr<BYTE> bytes(encrypted.pbData);
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char*>(bytes.get()), encrypted.cbData);
  ASSERT_TRUE(file.good());
}

TEST_F(CatjInputHistoryTest, KeepsAndRestoresAtMost8193Scalars) {
  constexpr std::string_view cat = "🐱";
  std::string cats;
  for (int i = 0; i < 8193; ++i) {
    cats += cat;
  }
  const std::string expected = cats.substr(cat.size()) + "𠮷";
  {
    CatjInputHistory history(path_);
    ASSERT_TRUE(history.Append(cats, true));
    EXPECT_EQ(history.Snapshot(), cats);

    ASSERT_TRUE(history.Append("𠮷😀", true));
    EXPECT_EQ(history.Snapshot(), cats.substr(3 * cat.size()) + "\n𠮷😀");

    ASSERT_TRUE(history.Append("終" + cats + "𠮷", true));
    EXPECT_EQ(history.Snapshot(), expected);
  }
  CatjInputHistory history(path_);
  ExpectRestored(history, expected);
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

TEST_F(CatjInputHistoryTest, PreservesVersionOneTextWhenLearningCorrections) {
  WriteVersionOneHistory(path_);
  {
    CatjInputHistory history(path_);
    history.RecordCorrection({"いじ", "維持", "意地", "を", "でも"},
                             history.CorrectionGeneration());
    history.Append("次の入力", true);
    ExpectRestored(history, "以前の入力\n次の入力");
    const auto snapshot = history.CorrectionSnapshot();
    ASSERT_TRUE(snapshot);
    ASSERT_EQ(snapshot->entries().size(), 1);
    EXPECT_EQ(snapshot->entries()[0].accepted, "意地");
  }

  CatjInputHistory history(path_);
  ExpectRestored(history, "以前の入力\n次の入力");
  const auto snapshot = history.CorrectionSnapshot();
  ASSERT_TRUE(snapshot);
  ASSERT_EQ(snapshot->entries().size(), 1);
  const auto& restored = snapshot->entries()[0];
  EXPECT_EQ(restored.reading, "いじ");
  EXPECT_EQ(restored.rejected, "維持");
  EXPECT_EQ(restored.accepted, "意地");
  EXPECT_EQ(restored.preceding_reading, "を");
  EXPECT_EQ(restored.following_reading, "でも");
}

TEST_F(CatjInputHistoryTest, PersistsCorrectionsWithoutConfirmedText) {
  {
    CatjInputHistory history(path_);
    history.RecordCorrection({"いじ", "維持", "意地", "を", "でも"},
                             history.CorrectionGeneration());
  }
  {
    CatjInputHistory history(path_);
    history.RecordCorrection({"はし", "橋", "箸", "", "をとる"},
                             history.CorrectionGeneration());
  }
  CatjInputHistory history(path_);
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  auto snapshot = history.CorrectionSnapshot();
  while (!snapshot && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(10ms);
    snapshot = history.CorrectionSnapshot();
  }
  ASSERT_TRUE(snapshot);
  ASSERT_EQ(snapshot->entries().size(), 2);
  EXPECT_EQ(snapshot->entries()[0].accepted, "意地");
  EXPECT_EQ(snapshot->entries()[1].accepted, "箸");
  EXPECT_TRUE(history.Snapshot().empty());
}

TEST_F(CatjInputHistoryTest, IgnoresInvalidUtf8AndTamperedFiles) {
  {
    CatjInputHistory history(path_);
    history.Append("保存した入力", true);
    EXPECT_FALSE(history.Append("\xF0\x9F", true));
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
    history.RecordCorrection({"いじ", "維持", "意地", "を", "でも"},
                             history.CorrectionGeneration());
  }
  {
    CatjInputHistory history(path_);
    history.Append("今回の入力", true);
    const uint64_t before_clear = history.CorrectionGeneration();
    history.RecordCorrection({"はし", "橋", "箸", "", "をとる"}, before_clear);
    EXPECT_TRUE(history.Clear());
    EXPECT_NE(history.CorrectionGeneration(), before_clear);
    EXPECT_FALSE(history.Append("消去前の確定通知", true, before_clear));
    history.RecordCorrection({"はし", "橋", "箸", "", "をとる"}, before_clear);
    EXPECT_TRUE(history.Snapshot().empty());
    EXPECT_FALSE(history.CorrectionSnapshot());
    EXPECT_FALSE(std::filesystem::exists(path_));
    EXPECT_TRUE(history.Append("消去後の入力", true,
                               history.CorrectionGeneration()));
  }
  CatjInputHistory history(path_);
  ExpectRestored(history, "消去後の入力");
  EXPECT_FALSE(history.CorrectionSnapshot());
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
