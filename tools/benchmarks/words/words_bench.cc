// Use the same driver and dictionary on both sides. No clock inside the IME.
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "base/init_mozc.h"
#include "base/system_util.h"
#include "config/config_handler.h"
#include "data_manager/oss/oss_data_manager.h"
#include "engine/engine.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/session_handler.h"

namespace {
using namespace mozc::commands;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;
struct Word { std::string roman, prefix, kana, target; };

void Check(bool ok, const std::string& detail) {
  if (!ok) throw std::runtime_error(detail);
}

class Trial {
 public:
  explicit Trial(mozc::SessionHandler& server) : server_(server) {
    Command c;
    c.mutable_input()->set_type(Input::CREATE_SESSION);
    Send(c);
    id_ = out_.id();
    Check(id_ != 0, "no session");
    Key(KeyEvent::ON);
  }

  void Measure(const Word& word, int pass) {
    Reset();
    std::string early;
    int64_t early_ns = 0;
    for (size_t i = 0; i < word.roman.size(); ++i) {
      Letter(word.roman[i]);
      if (i + 1 == word.prefix.size()) {
        Check(Reading() == word.kana.substr(0, word.kana.size() - 3),
              word.kana + " prefix");
        early = Candidates();
        early_ns = time_;
      }
    }
    Check(Reading() == word.kana, word.kana + " reading");
    const std::string full = Candidates();
    const auto full_ns = time_;
    Key(KeyEvent::SPACE);
    if (pass >= 0) {
      std::cout << pass << '\t' << word.kana << '\t' << word.target << '\t'
                << early_ns << '\t' << full_ns << '\t' << time_ << '\t'
                << early << '\t' << full << '\t' << Reading() << '\n';
    }
    Reset();
  }

  // One real commit, followed by an acknowledgement of exactly its output.
  // Keep unattainable targets in the evaluation denominator.
  bool Learn(const Word& word, bool fresh = true) {
    if (fresh) Reset();
    for (char letter : word.roman) Letter(letter);
    if (word.kana != word.target) {
      Key(KeyEvent::SPACE);
      if (Reading() != word.target) {
        int id = -1;
        for (const auto& candidate : out_.all_candidate_words().candidates()) {
          if (candidate.value() == word.target) {
            id = candidate.id();
            break;
          }
        }
        if (id < 0) { Reset(); return false; }
        Command select;
        Action(select, SessionCommand::SELECT_CANDIDATE)->set_id(id);
        Send(select);
      }
    }
    if (!out_.has_result()) Key(KeyEvent::ENTER);
    if (out_.result().value() != word.target) { Reset(); return false; }
    Check(out_.has_catj_correction_commit_id(), "no ID for " + word.target);
    Command ack;
    Action(ack, SessionCommand::CATJ_RECORD_CONFIRMED_TEXT);
    auto* field = ack.mutable_input()->mutable_context();
    field->set_catj_correction_commit_id(out_.catj_correction_commit_id());
    field->set_catj_history_starts_new_run(fresh);
    field->set_catj_confirmed_text(out_.result().value());
    Send(ack);
    Check(out_.consumed(), "unconfirmed " + word.target);
    return true;
  }

  // Two different predecessors for the same reading. Alternate them so
  // that the globally most recent target alone cannot solve both.
  void Pairs() {
    const Word shirt{"shatsu", "", "しゃつ", "シャツ"};
    const Word item{"koumoku", "", "こうもく", "項目"};
    const Word wash{"senntaku", "", "せんたく", "洗濯"};
    const Word choose{"senntaku", "", "せんたく", "選択"};
    for (int i = 0; i < 2; ++i) {
      Check(Learn(shirt) && Learn(wash, false), "wash pair");
      Check(Learn(item) && Learn(choose, false), "choice pair");
    }
    for (const auto& prev : {shirt, item}) {
      Check(Learn(prev), "previous word");
      for (char ch : wash.roman) Letter(ch);
      std::cout << "pair\t" << prev.target << '\t' << Candidates() << '\n';
      Reset();
    }
  }

 private:
  std::string Reading() const {
    std::string value;
    for (auto& part : out_.preedit().segment()) value += part.value();
    return value;
  }
  std::string Candidates() const {
    std::string result;
    for (auto& c : out_.candidate_window().candidate()) {
      if (!result.empty()) result += '|';
      result += c.value();
    }
    return result;
  }
  void Send(Command& c) {
    if (id_) c.mutable_input()->set_id(id_);
    c.mutable_input()->mutable_context()->set_input_field_type(Context::NORMAL);
    const auto start = Clock::now();
    const bool ok = server_.EvalCommand(&c);
    time_ = std::chrono::duration_cast<std::chrono::nanoseconds>(
        Clock::now() - start).count();
    Check(ok && c.has_output() && c.output().error_code() == Output::SESSION_SUCCESS,
          "session command failed");
    out_.Swap(c.mutable_output());
  }
  void Letter(char ch) {
    Command c;
    c.mutable_input()->set_type(Input::SEND_KEY);
    c.mutable_input()->mutable_key()->set_key_code(ch);
    Send(c);
  }
  void Key(KeyEvent::SpecialKey key) {
    Command c;
    c.mutable_input()->set_type(Input::SEND_KEY);
    c.mutable_input()->mutable_key()->set_special_key(key);
    Send(c);
  }
  static SessionCommand* Action(Command& c, SessionCommand::CommandType type) {
    c.mutable_input()->set_type(Input::SEND_COMMAND);
    auto* action = c.mutable_input()->mutable_command();
    action->set_type(type);
    return action;
  }
  void Reset() {
    Command c;
    Action(c, SessionCommand::RESET_CONTEXT);
    Send(c);
  }
  mozc::SessionHandler& server_;
  Output out_;
  uint64_t id_ = 0;
  int64_t time_ = 0;
};

int Run() {
  std::vector<Word> words;
  Word w;
  while (std::cin >> w.roman >> w.prefix >> w.kana >> w.target) {
    Check(w.roman.starts_with(w.prefix) && w.kana.size() >= 6, "bad input");
    words.push_back(w);
  }
  Check(!words.empty() && std::cin.eof(), "expecting a word list on stdin");
  const auto path = fs::temp_directory_path() /
      ("catj-words-" + std::to_string(Clock::now().time_since_epoch().count()));
  Check(fs::create_directory(path), "expected a new profile");
  const auto bytes = path.u8string();
  const std::string profile(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  mozc::SystemUtil::SetUserProfileDirectory(profile);
  char name[] = "words_bench";
  char* argv[] = {name, nullptr};
  char** args = argv;
  int argc = 1;
  mozc::InitMozc(argv[0], &argc, &args);
  Check(mozc::SystemUtil::GetUserProfileDirectory() == profile, "profile isolation");
  using Config = mozc::config::Config;
  auto config = mozc::config::ConfigHandler::GetCopiedConfig();
  config.set_history_learning_level(Config::DEFAULT_HISTORY);
  config.set_catj_context_scope(Config::CATJ_CONTEXT_FIELD);
  config.set_use_history_suggest(true);
  config.set_incognito_mode(false);
  config.set_preedit_method(Config::ROMAN);
  mozc::config::ConfigHandler::SetConfig(config);
  auto engine = mozc::Engine::CreateEngine(
      std::make_unique<const mozc::oss::OssDataManager>());
  Check(engine.ok(), "engine initialization");
  mozc::SessionHandler server(*std::move(engine));
  Trial trial(server);
  for (int stage = 0; stage < 2; ++stage) {
    if (stage) {
      for (const auto& word : words) {
        const bool committed = trial.Learn(word);
        std::cout << "learn\t" << word.kana << '\t' << committed << '\n';
      }
    }
    for (int lap = -1; lap < 3; ++lap) {
      for (const auto& word : words) {
        trial.Measure(word, lap < 0 ? -1 : stage * 3 + lap);
      }
    }
  }
  trial.Pairs();
  return 0;
}
}  // namespace
int main() {
  try { return Run(); }
  catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
