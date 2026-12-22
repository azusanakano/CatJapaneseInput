#include "win32/catj/input_history.h"

#include <windows.h>

#include <compressapi.h>
#include <dpapi.h>
#include <wil/resource.h>

#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc::win32 {
namespace {

using namespace std::chrono_literals;
constexpr size_t kHistoryBytes = 32 * 1024;

class CatjInputHistoryTest : public ::testing::Test {
 protected:
  const TempDirectory dir_ = mozc::testing::MakeTempDirectoryOrDie();
  const std::filesystem::path path_ =
      std::filesystem::path(
          std::u8string(dir_.path().begin(), dir_.path().end())) /
      L"history.bin";
};

TEST_F(CatjInputHistoryTest, EfficiencyOptInPersistenceAndRevocation) {
  CatjInputHistory server(path_);
  auto& log = server.efficiency();
  EXPECT_EQ(log.Epoch(), 0);
  CatjEfficiencyLog settings(path_);
  CatjEfficiencyLog::Days days{};
  bool recording = true;
  EXPECT_TRUE(settings.Read(days, &recording));
  EXPECT_FALSE(recording);
  EXPECT_TRUE(settings.Reset());
  EXPECT_TRUE(settings.SetEnabled(false));
  EXPECT_FALSE(std::filesystem::exists(path_.wstring() + L".efficiency"));
  ASSERT_TRUE(settings.SetEnabled(true));
  EXPECT_TRUE(std::filesystem::exists(path_.wstring() + L".efficiency"));
  const auto epoch = log.Epoch();
  ASSERT_NE(epoch, 0);
  const catj::EfficiencySample sample{.epoch = epoch, .keys = 4, .characters = 2,
      .converted = true, .initial = true, .offered = true, .top3 = true};
  log.Record(sample);
  log.Record(sample);
  ASSERT_TRUE(settings.Read(days, &recording));
  EXPECT_TRUE(recording);
  EXPECT_EQ(days[0].commits, 2);
  ASSERT_TRUE(settings.SetEnabled(false));
  log.Record(sample);
  ASSERT_TRUE(settings.Read(days, &recording));
  EXPECT_FALSE(recording);
  EXPECT_EQ(days[0].commits, 2);
  EXPECT_EQ(days[0].initial, 2);
  EXPECT_EQ(days[0].top1, 0);
  EXPECT_EQ(days[0].top3, 2);
  EXPECT_EQ(days[0].characters, 4);
  EXPECT_EQ(days[0].keys, 8);
  ASSERT_TRUE(settings.SetEnabled(true));
  log.Record(sample);
  ASSERT_TRUE(settings.Read(days));
  EXPECT_EQ(days[0].commits, 2);
  ASSERT_TRUE(server.Clear());
  EXPECT_NE(log.Epoch(), 0);
  log.Record(sample);
  ASSERT_TRUE(settings.Read(days));
  EXPECT_EQ(days[0].commits, 0);
}

TEST_F(CatjInputHistoryTest, EfficiencyRetainsThirtyActiveDays) {
  {
    CatjEfficiencyLog log(path_);
    ASSERT_TRUE(log.SetEnabled(true));
    for (uint32_t day = 1; day <= 31; ++day) {
      log.Record({.epoch = log.Epoch(), .keys = 2, .characters = 1},
                 20260100 + day);
    }
  }
  CatjEfficiencyLog reopened(path_);
  EXPECT_NE(reopened.Epoch(), 0);
  CatjEfficiencyLog::Days days{};
  ASSERT_TRUE(reopened.Read(days));
  EXPECT_EQ(days.front().date, 20260131);
  EXPECT_EQ(days.back().date, 20260102);
  CatjEfficiencyLog::Day total{};
  for (const auto& day : days) total.AddCounts(day);
  EXPECT_EQ(total.commits, 30);
  EXPECT_EQ(total.characters, 30);
  EXPECT_EQ(total.keys, 60);
  EXPECT_TRUE(reopened.Reset());
  EXPECT_TRUE(reopened.Read(days));
  EXPECT_EQ(days.front().date, 0);
}

TEST_F(CatjInputHistoryTest, EfficiencyRejectsUnknownFormat) {
  const std::filesystem::path file = path_.wstring() + L".efficiency";
  std::ofstream(file, std::ios::binary) << "unknown";
  CatjEfficiencyLog settings(path_);
  CatjEfficiencyLog::Days days{};
  EXPECT_FALSE(settings.Read(days));
  EXPECT_FALSE(settings.SetEnabled(true));
  EXPECT_EQ(settings.Epoch(), 0);
  EXPECT_EQ(std::filesystem::file_size(file), 7);
}

TEST_F(CatjInputHistoryTest, EfficiencyReadLeavesEmptyFileUntouched) {
  const std::filesystem::path file = path_.wstring() + L".efficiency";
  std::ofstream(file, std::ios::binary).close();
  CatjEfficiencyLog settings(path_);
  CatjEfficiencyLog::Days days{};
  EXPECT_TRUE(settings.Read(days));
  EXPECT_EQ(settings.Epoch(), 0);
  EXPECT_EQ(std::filesystem::file_size(file), 0);
  ASSERT_TRUE(settings.SetEnabled(true));
  EXPECT_NE(settings.Epoch(), 0);
}

TEST_F(CatjInputHistoryTest, EfficiencyRecoversInterruptedFirstOptIn) {
  const std::filesystem::path file = path_.wstring() + L".efficiency";
  // Mapping extended the file, but the format marker was never written.
  const std::string empty(2656, '\0');
  std::ofstream(file, std::ios::binary) << empty;
  CatjEfficiencyLog settings(path_);
  CatjEfficiencyLog::Days days{};
  bool enabled = true;
  ASSERT_TRUE(settings.Read(days, &enabled));
  EXPECT_FALSE(enabled);
  EXPECT_EQ(days, CatjEfficiencyLog::Days{});
  EXPECT_EQ(std::ifstream(file, std::ios::binary).peek(), 0);
  ASSERT_TRUE(settings.SetEnabled(true));
  CatjEfficiencyLog server(path_);
  ASSERT_NE(server.Epoch(), 0);
  server.Record({.epoch = server.Epoch(), .keys = 2, .characters = 1});
  ASSERT_TRUE(settings.Read(days));
  EXPECT_EQ(days.front().commits, 1);
}

TEST_F(CatjInputHistoryTest, EfficiencyRejectsNonemptyUnmarkedFile) {
  const std::filesystem::path file = path_.wstring() + L".efficiency";
  std::string unknown(2656, '\0');
  unknown.back() = 1;
  std::ofstream(file, std::ios::binary) << unknown;
  CatjEfficiencyLog settings(path_);
  EXPECT_FALSE(settings.SetEnabled(true));
  EXPECT_FALSE(settings.Reset());
  EXPECT_EQ(settings.Epoch(), 0);
  std::ifstream saved(file, std::ios::binary);
  EXPECT_EQ(std::string(std::istreambuf_iterator<char>(saved), {}), unknown);
}

TEST_F(CatjInputHistoryTest, EfficiencyReleasesWatcherAfterFirstOptIn) {
  CatjEfficiencyLog server(path_);
  CatjEfficiencyLog settings(path_);
  ASSERT_TRUE(settings.SetEnabled(true));
  const auto epoch = settings.Epoch();
  ASSERT_NE(epoch, 0);
  // Several sessions can see the same directory change at once.
  std::array<uint64_t, 4> observed{};
  std::barrier start(observed.size());
  std::vector<std::thread> readers;
  for (auto& value : observed) {
    readers.emplace_back([&] {
      start.arrive_and_wait();
      value = server.Epoch();
    });
  }
  for (auto& reader : readers) reader.join();
  for (auto value : observed) EXPECT_EQ(value, epoch);

  // A directory notification keeps a read handle on the directory.
  wil::unique_hfile exclusive(CreateFileW(
      path_.parent_path().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  EXPECT_TRUE(exclusive) << GetLastError();
}

TEST_F(CatjInputHistoryTest, EfficiencyRetriesAfterExclusiveAccess) {
  {
    CatjEfficiencyLog settings(path_);
    ASSERT_TRUE(settings.SetEnabled(true));
  }
  const auto file = path_.wstring() + L".efficiency";
  wil::unique_hfile busy(CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr,
                                     OPEN_EXISTING, 0, nullptr));
  ASSERT_TRUE(busy);
  CatjEfficiencyLog server(path_);
  EXPECT_EQ(server.Epoch(), 0);
  busy.reset();
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (!server.Epoch() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(20ms);
  }
  EXPECT_NE(server.Epoch(), 0);
}

void ExpectRestored(CatjInputHistory& history, std::string_view expected) {
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (history.Snapshot() != expected &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(10ms);
  }
  const std::string restored = history.Snapshot();
  ASSERT_EQ(restored.size(), expected.size());
  EXPECT_EQ(restored, expected);
}

void WriteStoredHistory(const std::filesystem::path& path,
                        std::string_view text,
                        const catj::CorrectionHistory* corrections = nullptr,
                        std::string_view format = {}) {
  if (format.empty()) {
    format = corrections ? "CatjInputHistory2" : "CatjInputHistory1";
  }
  std::string contents;
  if (corrections) {
    for (size_t i = 0; i < 4; ++i) {
      contents.push_back(static_cast<char>((text.size() >> (i * 8)) & 0xff));
    }
    contents.append(text);
    contents.append(corrections->Serialize());
    text = contents;
  }
  std::vector<BYTE> payload(format.size() + text.size() + 1024);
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

TEST_F(CatjInputHistoryTest, WordPairsSurviveRestartAndRespectBothClearOperations) {
  using catj::CommittedSegment;
  const CommittedSegment sequence[] = {{"しゃつ", "シャツ"}, {"せんたく", "洗濯"}};
  const CommittedSegment other[] = {{"せんたく", "選択"}};
  {
    CatjInputHistory history(path_);
    const auto generation = history.CorrectionGeneration();
    history.LearnWords(sequence, "", generation);
    history.LearnWords(other, "項目", generation);
    history.LearnWords(other, "項目", generation);
    ASSERT_TRUE(history.Append(std::string(32768, 'x'), true));
  }
  {
    CatjInputHistory history(path_);
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (history.PredictWords("せんた", "").empty() &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(10ms);
    }
    auto ranked = history.PredictWords("せんた", "シャツ");
    ASSERT_EQ(ranked.size(), 2);
    EXPECT_EQ(ranked[0].value, "洗濯");
    EXPECT_EQ(ranked[0].pairs, 1);
    EXPECT_EQ(ranked[1].hits, 2);
    auto unpaired = history.PredictWords("せんた", "");
    ASSERT_EQ(unpaired.size(), 2);
    EXPECT_EQ(unpaired[0].value, "選択");
    EXPECT_TRUE(history.ForgetWord("せんたく", "洗濯"));
    EXPECT_EQ(history.PredictWords("せんた", "シャツ").size(), 1);
    const auto generation = history.CorrectionGeneration();
    ASSERT_TRUE(history.ClearWords());
    history.LearnWords(sequence, "", generation);
    EXPECT_TRUE(history.PredictWords("せんた", "").empty());
    ExpectRestored(history, std::string(32768, 'x'));
    history.LearnWords(sequence, "", history.CorrectionGeneration());
    EXPECT_EQ(history.PredictWords("せんた", "").size(), 1);
    ASSERT_TRUE(history.Clear());
    EXPECT_TRUE(history.PredictWords("せんた", "").empty());
  }
  EXPECT_FALSE(std::filesystem::exists(path_.wstring() + L".words"));
}

TEST_F(CatjInputHistoryTest, RestoresWordFileLargerThanInitialBuffer) {
  std::string last;
  {
    CatjInputHistory history(path_);
    const auto generation = history.CorrectionGeneration();
    for (uint32_t i = 0; i < 10000; ++i) {
      std::string key = "に";
      for (uint32_t n = i; n; n /= 16) {
        key.append("あいうえおかきくけこさしすせそた", 3 * (n % 16), 3);
      }
      const catj::CommittedSegment part[] = {{key, key}};
      history.LearnWords(part, "単語", generation);
      last = key;
    }
  }
  ASSERT_GT(std::filesystem::file_size(path_.wstring() + L".words"), 65536);
  CatjInputHistory history(path_);
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (history.PredictWords(last, "単語").empty() &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(10ms);
  }
  auto restored = history.PredictWords(last, "単語");
  ASSERT_EQ(restored.size(), 1);
  EXPECT_EQ(restored[0].pairs, 1);
}

TEST_F(CatjInputHistoryTest, SharesScoringTextOnlyUntilItChanges) {
  CatjInputHistory history(path_);
  EXPECT_FALSE(history.ScoringSnapshot());
  ASSERT_TRUE(history.Append("か\u3099", true));
  const auto first = history.ScoringSnapshot();
  ASSERT_TRUE(first);
  EXPECT_EQ(first, history.ScoringSnapshot());
  EXPECT_EQ(first->original_size(), 6);
  EXPECT_EQ(first->normalized(), "が");
  ASSERT_TRUE(history.Append("く", false));
  const auto second = history.ScoringSnapshot();
  ASSERT_TRUE(second);
  EXPECT_NE(first, second);
  EXPECT_EQ(second->normalized(), "がく");
  EXPECT_EQ(first->normalized(), "が");  // A concurrent reader owns its snapshot.
  ASSERT_TRUE(history.Clear());
  EXPECT_FALSE(history.ScoringSnapshot());
  ASSERT_TRUE(history.Append("新", false));
  ASSERT_TRUE(history.ScoringSnapshot());
  EXPECT_EQ(history.ScoringSnapshot()->normalized(), "新");
}

TEST_F(CatjInputHistoryTest, TextAndCorrectionSnapshotsChangeIndependently) {
  CatjInputHistory history(path_);
  const auto generation = history.CorrectionGeneration();
  ASSERT_TRUE(history.Append("入力", true));
  const auto text = history.ScoringSnapshot();
  ASSERT_TRUE(text);
  history.RecordCorrection({"はし", "橋", "箸", "", ""}, generation);
  const auto first = history.CorrectionSnapshot();
  ASSERT_TRUE(first);
  EXPECT_EQ(text, history.ScoringSnapshot());
  ASSERT_TRUE(history.Append("の続き", false));
  EXPECT_EQ(first, history.CorrectionSnapshot());
  history.RecordCorrection({"はし", "箸", "端", "", "", "橋"}, generation);
  const auto second = history.CorrectionSnapshot();
  ASSERT_TRUE(second);
  EXPECT_NE(first, second);
  ASSERT_EQ(second->entries().size(), 1);
  EXPECT_EQ(second->entries()[0].rejected, "橋");
  EXPECT_EQ(second->entries()[0].accepted, "端");
  EXPECT_EQ(first->entries()[0].accepted, "箸");
  ASSERT_TRUE(history.Clear());
  EXPECT_FALSE(history.CorrectionSnapshot());
  EXPECT_EQ(second->entries()[0].accepted, "端");
}

TEST_F(CatjInputHistoryTest, InvalidCorrectionDoesNotInvalidateOrRewriteHistory) {
  catj::CorrectionHistory corrections;
  corrections.Record({"はし", "橋", "箸", "", ""});
  WriteStoredHistory(path_, "入力", &corrections);
  const auto ciphertext = [&] {
    std::ifstream file(path_, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
  };
  const auto original = ciphertext();
  ASSERT_FALSE(original.empty());
  // Watch the isolated directory through worker shutdown. This catches
  // temporary writes and renames as well as replacement of the main file.
  const wil::unique_hfind_change writes(FindFirstChangeNotificationW(
      path_.parent_path().c_str(), FALSE,
      FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE));
  ASSERT_TRUE(writes);
  {
    CatjInputHistory history(path_);
    ExpectRestored(history, "入力");
    const auto generation = history.CorrectionGeneration();
    const auto saved = history.CorrectionSnapshot();
    const auto text = history.ScoringSnapshot();
    ASSERT_TRUE(saved);
    history.RecordCorrection({"はし", "箸", "箸", "", ""}, generation);
    EXPECT_EQ(history.CorrectionGeneration(), generation);
    EXPECT_EQ(history.CorrectionSnapshot(), saved);
    EXPECT_EQ(history.ScoringSnapshot(), text);
  }
  EXPECT_EQ(WaitForSingleObject(writes.get(), 0), WAIT_TIMEOUT);
  EXPECT_EQ(ciphertext(), original);
}

TEST_F(CatjInputHistoryTest, SkippingExpensiveNfcPreservesStoredInput) {
  std::string input = "x";
  for (int i = 0; i < 32; ++i) input += "\u0344";
  for (int i = 0; i < 32; ++i) input += "\u0f73";
  {
    CatjInputHistory history(path_);
    ASSERT_TRUE(history.Append(input, true));
    const auto snapshot = history.ScoringSnapshot();
    ASSERT_TRUE(snapshot);
    EXPECT_TRUE(snapshot->normalized().empty());
    EXPECT_EQ(history.Snapshot(), input);
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, input);
}

TEST_F(CatjInputHistoryTest, KeepsAndRestoresNewest32KiB) {
  const std::string full(kHistoryBytes, 'x');
  const std::string expected = full.substr(4) + "\n終";
  {
    CatjInputHistory history(path_);
    ASSERT_TRUE(history.Append("以前" + full, true));
    EXPECT_TRUE(history.Snapshot() == full);
    ASSERT_TRUE(history.Append("終", true));
    EXPECT_TRUE(history.Snapshot() == expected);
  }
  CatjInputHistory history(path_);
  ExpectRestored(history, expected);
}

TEST_F(CatjInputHistoryTest, DropsPartialLeadingScalarAtByteBoundary) {
  const std::string suffix(kHistoryBytes - 1, 'x');
  WriteStoredHistory(path_, "以前の入力");
  {
    CatjInputHistory history(path_);
    ASSERT_TRUE(history.Append("🐱" + suffix, true));
    EXPECT_TRUE(history.Snapshot() == suffix);
  }
  CatjInputHistory history(path_);
  ExpectRestored(history, suffix);
}

std::string PreviousMaximumHistory() {
  std::string text;
  for (int i = 0; i < 8193; ++i) {
    text += "🐱";
  }
  return text;
}

TEST_F(CatjInputHistoryTest, TrimsOversizeVersionOneOnRestore) {
  const std::string text = PreviousMaximumHistory();
  WriteStoredHistory(path_, text);
  CatjInputHistory history(path_);
  ExpectRestored(history, std::string_view(text).substr(4));
}

TEST_F(CatjInputHistoryTest, TrimsOversizeVersionTwoAndRestoresCorrections) {
  const std::string text = PreviousMaximumHistory();
  catj::CorrectionHistory corrections;
  corrections.Record({"いじ", "維持", "意地", "を", "でも"});
  WriteStoredHistory(path_, text, &corrections);
  CatjInputHistory history(path_);
  ExpectRestored(history, std::string_view(text).substr(4));
  const auto restored = history.CorrectionSnapshot();
  ASSERT_TRUE(restored);
  ASSERT_EQ(restored->entries().size(), 1);
  EXPECT_EQ(restored->entries()[0].accepted, "意地");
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
  WriteStoredHistory(path_, "以前の入力");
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

TEST_F(CatjInputHistoryTest, LockedClearMarkerCannotEraseNewerHistory) {
  WriteStoredHistory(path_, "before");
  auto marker = path_;
  marker += L".cleared";
  wil::unique_hfile marker_lock;
  {
    CatjInputHistory history(path_);
    ExpectRestored(history, "before");
    wil::unique_hfile file(CreateFileW(path_.c_str(), GENERIC_READ,
                                      FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(file);
    EXPECT_FALSE(history.Clear());
    marker_lock.reset(CreateFileW(marker.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(marker_lock);
    file.reset();
    EXPECT_FALSE(history.Clear());
    EXPECT_FALSE(std::filesystem::exists(path_));
    ASSERT_TRUE(history.Append("after", true));
    history.RecordCorrection({"はし", "橋", "箸", "", ""}, history.CorrectionGeneration());
  }
  EXPECT_TRUE(std::filesystem::exists(marker));
  EXPECT_FALSE(std::filesystem::exists(path_));
  marker_lock.reset();
  for (int restart = 0; restart < 2; ++restart) {
    CatjInputHistory restored(path_);
    ExpectRestored(restored, "after");
    ASSERT_TRUE(restored.CorrectionSnapshot());
    EXPECT_FALSE(std::filesystem::exists(marker));
    EXPECT_TRUE(std::filesystem::exists(path_));
  }
}

TEST_F(CatjInputHistoryTest, AnotherClearAlsoCoversLockedPostClearInput) {
  auto pending = path_;
  pending += L".pending";
  WriteStoredHistory(pending, "after first clear");
  {
    const wil::unique_hfile lock(CreateFileW(pending.c_str(), GENERIC_READ,
                                            FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(lock);
    CatjInputHistory history(path_);
    EXPECT_FALSE(history.Clear());
  }
  {
    CatjInputHistory history(path_);
    ASSERT_TRUE(history.Append("after second clear", true));
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, "after second clear");
  EXPECT_FALSE(std::filesystem::exists(pending));
}

// Observing two cleanups proves the first read failed before unlocking.
// No write has been requested yet, so only Restore can remove this file.
void WaitForRestoreRetry(const std::filesystem::path& path) {
  auto temporary = path;
  temporary += L".tmp";
  for (int i = 0; i < 2; ++i) {
    ASSERT_TRUE(std::ofstream(temporary, std::ios::binary).put('x').good());
    const wil::unique_hfind_change changed(FindFirstChangeNotificationW(
        path.parent_path().c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME));
    ASSERT_TRUE(changed);
    if (std::filesystem::exists(temporary)) {
      ASSERT_EQ(WaitForSingleObject(changed.get(), 5000), WAIT_OBJECT_0);
    }
    ASSERT_FALSE(std::filesystem::exists(temporary));
  }
}

TEST_F(CatjInputHistoryTest, ForgetDuringStartupSurvivesRestoreAndRestart) {
  const catj::CommittedSegment paper[] = {{"かみ", "紙"}};
  const catj::CommittedSegment bridge[] = {{"はし", "橋"}};
  const catj::CommittedSegment cat[] = {{"ねこ", "猫"}};
  {
    CatjInputHistory history(path_);
    const auto generation = history.CorrectionGeneration();
    history.LearnWords(paper, "印刷", generation);
    history.LearnWords(bridge, "川", generation);
    history.LearnWords(cat, "", generation);
  }
  {
    const std::filesystem::path words = path_.wstring() + L".words";
    wil::unique_hfile lock(CreateFileW(words.c_str(), GENERIC_READ, 0, nullptr,
                                      OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(lock);
    CatjInputHistory history(path_);
    ASSERT_NO_FATAL_FAILURE(WaitForRestoreRetry(words));
    const auto generation = history.CorrectionGeneration();
    history.LearnWords(paper, "", generation);
    history.LearnWords(bridge, "", generation);
    ASSERT_TRUE(history.ForgetWord("かみ", "紙"));
    ASSERT_TRUE(history.ForgetWord("はし", "橋"));
    history.LearnWords(paper, "用紙", generation);
    lock.reset();  // Shutdown must merge the old file before saving.
  }
  CatjInputHistory restored(path_);
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (restored.PredictWords("ねこ", "").empty() &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(10ms);
  }
  ASSERT_EQ(restored.PredictWords("ねこ", "").size(), 1);
  EXPECT_TRUE(restored.PredictWords("はし", "川").empty());
  const auto learned = restored.PredictWords("かみ", "印刷");
  ASSERT_EQ(learned.size(), 1);
  EXPECT_EQ(learned[0].hits, 1);
  EXPECT_EQ(learned[0].pairs, 0);
}

TEST_F(CatjInputHistoryTest, RetriesStartupReadAndMergesBothHistoriesOnce) {
  catj::CorrectionHistory corrections;
  corrections.Record({"いじ", "維持", "意地", "を", "でも"});
  WriteStoredHistory(path_, "以前", &corrections);
  {
    wil::unique_hfile lock(CreateFileW(path_.c_str(), GENERIC_READ, 0, nullptr,
                                      OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(lock);
    CatjInputHistory history(path_);
    ASSERT_NO_FATAL_FAILURE(WaitForRestoreRetry(path_));
    ASSERT_TRUE(history.Append("新しい", true));
    ASSERT_TRUE(history.Append("入力", false));
    history.RecordCorrection({"はし", "橋", "箸", "", "をとる"},
                             history.CorrectionGeneration());
    const auto pending = history.ScoringSnapshot();
    ASSERT_TRUE(pending);
    EXPECT_EQ(pending->normalized(), "新しい入力");
    lock.reset();
    ExpectRestored(history, "以前\n新しい入力");
    const auto merged = history.ScoringSnapshot();
    ASSERT_TRUE(merged);
    EXPECT_NE(pending, merged);
    EXPECT_EQ(merged->normalized(), "以前\n新しい入力");
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, "以前\n新しい入力");
  const auto snapshot = restored.CorrectionSnapshot();
  ASSERT_TRUE(snapshot);
  ASSERT_EQ(snapshot->entries().size(), 2);
  EXPECT_EQ(snapshot->entries()[0].accepted, "意地");
  EXPECT_EQ(snapshot->entries()[1].accepted, "箸");
}

TEST_F(CatjInputHistoryTest, ShutdownNeverReplacesUnreadableHistory) {
  WriteStoredHistory(path_, "以前");
  {
    // Deny reads while still sharing delete access.
    const wil::unique_hfile lock(CreateFileW(path_.c_str(), GENERIC_READ,
                                             FILE_SHARE_DELETE, nullptr,
                                             OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(lock);
    CatjInputHistory history(path_);
    ASSERT_TRUE(history.Append("新しい入力", true));
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, "以前");
}

TEST_F(CatjInputHistoryTest, ShutdownRetriesStartupReadBeforeSaving) {
  WriteStoredHistory(path_, "以前");
  {
    wil::unique_hfile lock(CreateFileW(path_.c_str(), GENERIC_READ, 0, nullptr,
                                      OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(lock);
    CatjInputHistory history(path_);
    ASSERT_NO_FATAL_FAILURE(WaitForRestoreRetry(path_));
    ASSERT_TRUE(history.Append("新しい入力", true));
    lock.reset();
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, "以前\n新しい入力");
}

TEST_F(CatjInputHistoryTest, ClearSupersedesUnreadableStartupHistory) {
  catj::CorrectionHistory corrections;
  corrections.Record({"いじ", "維持", "意地", "を", "でも"});
  WriteStoredHistory(path_, "以前", &corrections);
  {
    wil::unique_hfile lock(CreateFileW(path_.c_str(), GENERIC_READ,
                                      FILE_SHARE_DELETE, nullptr,
                                      OPEN_EXISTING, 0, nullptr));
    ASSERT_TRUE(lock);
    CatjInputHistory history(path_);
    ASSERT_NO_FATAL_FAILURE(WaitForRestoreRetry(path_));
    ASSERT_TRUE(history.Append("消す入力", true));
    history.RecordCorrection({"はし", "橋", "箸", "", "をとる"},
                             history.CorrectionGeneration());
    ASSERT_TRUE(history.Clear());
    lock.reset();
    ASSERT_TRUE(history.Append("残す入力", true));
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, "残す入力");
  EXPECT_FALSE(restored.CorrectionSnapshot());
}

TEST_F(CatjInputHistoryTest, PreservesAnUnknownFormatUntilExplicitClear) {
  WriteStoredHistory(path_, "以前", nullptr, "CatjInputHistory3");
  const auto bytes = [this] {
    std::ifstream file(path_, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
  };
  const std::string original = bytes();
  ASSERT_FALSE(original.empty());
  {
    CatjInputHistory history(path_);
    ASSERT_TRUE(history.Append("新しい入力", true));
  }
  EXPECT_EQ(bytes(), original);
  {
    CatjInputHistory history(path_);
    ASSERT_TRUE(history.Clear());
    ASSERT_TRUE(history.Append("残す入力", true));
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, "残す入力");
}

// Deny replacement while allowing the initial read. Wait for the worker to
// create and discard its temporary file before releasing the lock.
void FailFirstSave(const std::filesystem::path& path,
                   CatjInputHistory& history) {
  ASSERT_NO_FATAL_FAILURE(ExpectRestored(history, "以前"));
  const wil::unique_hfile lock(CreateFileW(path.c_str(), GENERIC_READ,
                                           FILE_SHARE_READ, nullptr,
                                           OPEN_EXISTING, 0, nullptr));
  ASSERT_TRUE(lock);
  const wil::unique_hfind_change changed(FindFirstChangeNotificationW(
      path.parent_path().c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME));
  ASSERT_TRUE(changed);
  ASSERT_TRUE(history.Append("新しい入力", true));
  ASSERT_EQ(WaitForSingleObject(changed.get(), 5000), WAIT_OBJECT_0);
  auto temporary = path;
  temporary += L".tmp";
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (std::filesystem::exists(temporary) &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(10ms);
  }
  ASSERT_FALSE(std::filesystem::exists(temporary));
}

TEST_F(CatjInputHistoryTest, RetriesFailedSaveWithoutFurtherInput) {
  WriteStoredHistory(path_, "以前");
  // Ensure the next write is observable even on a coarse file system clock.
  std::filesystem::last_write_time(
      path_, std::filesystem::file_time_type::clock::now() - 1h);
  const auto old_time = std::filesystem::last_write_time(path_);
  {
    CatjInputHistory history(path_);
    ASSERT_NO_FATAL_FAILURE(FailFirstSave(path_, history));
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (std::filesystem::last_write_time(path_) == old_time &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(10ms);
    }
    ASSERT_NE(std::filesystem::last_write_time(path_), old_time);
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, "以前\n新しい入力");
}

TEST_F(CatjInputHistoryTest, FlushesFailedSaveOnShutdown) {
  WriteStoredHistory(path_, "以前");
  {
    CatjInputHistory history(path_);
    ASSERT_NO_FATAL_FAILURE(FailFirstSave(path_, history));
  }
  CatjInputHistory restored(path_);
  ExpectRestored(restored, "以前\n新しい入力");
}

TEST_F(CatjInputHistoryTest, ClearCancelsFailedSave) {
  WriteStoredHistory(path_, "以前");
  {
    CatjInputHistory history(path_);
    ASSERT_NO_FATAL_FAILURE(FailFirstSave(path_, history));
    ASSERT_TRUE(history.Clear());
  }
  EXPECT_FALSE(std::filesystem::exists(path_));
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
