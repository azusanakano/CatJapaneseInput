// Standalone Windows test binary. Runs an OSS engine in-process.
// No TSF registration, IPC, access to foreground text or real typing history.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "base/init_mozc.h"
#include "base/system_util.h"
#include "config/config_handler.h"
#include "data_manager/oss/oss_data_manager.h"
#include "engine/engine.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/session_handler.h"
#include "session/catj_bench_build.h"
#include "session/catj_bench_html.h"
#ifdef _WIN32
#include <windows.h>
#endif

namespace catj_bench {
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
using mozc::commands::Command;
using mozc::commands::Context;
using mozc::commands::Input;
using mozc::commands::KeyEvent;
using mozc::commands::Output;
using mozc::commands::SessionCommand;
using mozc::config::Config;
using mozc::config::ConfigHandler;
using mozc::SystemUtil;

std::string Utf8(const fs::path& p) {
  const auto bytes=p.u8string();
  return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
fs::path Fresh(const fs::path& parent, const std::string& prefix) {
  auto id=std::chrono::duration_cast<std::chrono::microseconds>(
    std::chrono::system_clock::now().time_since_epoch()).count();
  for (int attempt=0;attempt<100;++attempt) {
    auto p=parent/(prefix+std::to_string(id+attempt));
    if (fs::create_directory(p)) return p;
  }
  throw std::runtime_error("Cannot create a new private directory");
}

#ifdef _WIN32
std::string RegString(const wchar_t* key, const wchar_t* value) {
  wchar_t buffer[512]{};
  DWORD bytes=sizeof(buffer);
  if (RegGetValueW(HKEY_LOCAL_MACHINE,key,value,RRF_RT_REG_SZ,nullptr,buffer,&bytes)!=ERROR_SUCCESS)
    return "unknown";
  return Utf8(fs::path(buffer));
}
std::string Power() {
  SYSTEM_POWER_STATUS status{};
  if (!GetSystemPowerStatus(&status)) return "unknown";
  return status.ACLineStatus==1 ? "AC" : status.ACLineStatus==0 ? "battery" : "unknown";
}
#else
std::string Power() { return "unavailable"; }
#endif

std::string Metadata(const Plan& p) {
  std::ostringstream out;
  out << "CatjHistoryBench 1.0  |  release_build  |  windows-x86_64\n"
      << "CatJapaneseInput source match = " << kRef
      << "\nMozc base = a4541df29db443b49f81cf54665873b68fde9efa"
      << "\nmodel SHA-256 = " << kModel << "\ndictionary SHA-256 = " << kDictionary
      << "\nrounds = " << p.rounds << "   cycles/block = " << p.cycles
      << "   warmup cycles/block = " << p.warmups << "   N/cell = " << Samples(p)
      << "\ncases = kaitou, hashi, ame, kami   |   settle/block = 350 ms"
      << "\nmode order = alternating per word across measured cycles"
      << "\nUTF-8 KiB = 0 / 8 / 16 / 32   |   nominal budget (ms) = 2 / 3.5 / 5 / 8"
      << "\nclock = steady_clock   |   boundary = SessionHandler::EvalCommand"
      << "\nlogical CPUs = " << std::thread::hardware_concurrency() << '\n';
#ifdef _WIN32
  constexpr auto key=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
  out << "Windows build = " << RegString(key,L"CurrentBuildNumber") << " " << RegString(key,L"DisplayVersion")
      << "\nCPU = " << RegString(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",L"ProcessorNameString") << '\n';
  MEMORYSTATUSEX memory{};
  memory.dwLength=sizeof(memory);
  if (GlobalMemoryStatusEx(&memory)) out << "physical RAM (MiB) = " << memory.ullTotalPhys/1048576 << '\n';
  SYSTEMTIME now{};
  GetLocalTime(&now);
  out << "local start = " << now.wYear << '-' << now.wMonth << '-' << now.wDay << ' '
      << now.wHour << ':' << now.wMinute << ':' << now.wSecond << '\n';
#endif
  out << "power at start = " << Power() << '\n';
  return out.str();
}

// A fresh, dedicated profile is selected before InitMozc and engine creation.
// There is no option to point this at a user's existing profile.
struct Profile {
  const fs::path dir=Fresh(fs::absolute(fs::temp_directory_path()),"catj-bench-");
  const std::string path=Utf8(dir);
  Profile() {
    SystemUtil::SetUserProfileDirectory(path);
    Verify();
  }
  void Verify() const {
    Require(!path.empty() && SystemUtil::GetUserProfileDirectory()==path &&
            !fs::is_symlink(dir) && fs::is_directory(dir), "Profile isolation failed");
  }
  ~Profile() {
    std::error_code ec;
    fs::remove_all(dir,ec);
    if (ec) std::cerr << "Temporary profile cleanup incomplete: " << path << '\n';
  }
};
std::string Reading(const Output& out) {
  std::string text;
  for (int i=0;i<out.preedit().segment_size();++i) text+=out.preedit().segment(i).value();
  return text;
}
class Runner {
 public:
  Runner(mozc::SessionHandler& server,const Profile& profile)
      : server_(server),profile_(profile) {
    Require(server_.IsAvailable(),"Session handler unavailable");
    Command create;
    auto* in=create.mutable_input();
    in->set_type(Input::CREATE_SESSION);
    in->mutable_capability()->set_text_deletion(mozc::commands::Capability::DELETE_PRECEDING_TEXT);
    Send(create);
    id_=create.output().id();
    Require(id_!=0,"No session ID");
    Command on;
    Key(on)->set_special_key(KeyEvent::ON);
    Send(on);
  }
  void Close() {
    Command end;
    end.mutable_input()->set_type(Input::DELETE_SESSION);
    Send(end);
  }
  void Seed(int kib) {
    Reset();
    profile_.Verify();
    Command clear;
    clear.mutable_input()->set_type(Input::CLEAR_USER_HISTORY);
    Send(clear);
    if (kib) {
      Command record;
      auto* in=record.mutable_input();
      in->set_type(Input::SEND_COMMAND);
      in->mutable_command()->set_type(SessionCommand::CATJ_RECORD_CONFIRMED_TEXT);
      auto* ctx=in->mutable_context();
      ctx->set_input_field_type(Context::NORMAL);
      ctx->set_catj_history_starts_new_run(true);
      ctx->set_catj_confirmed_text(History(kib));
      Send(record);
      Require(record.output().consumed(),"Synthetic history was rejected");
    }
    // Outside timing. Reduce overlap with the asynchronous 250 ms write delay.
    std::this_thread::sleep_for(std::chrono::milliseconds(350));
  }
  Sample Measure(int round,int pos,int cycle,int word,int kib,bool prediction) {
    Reset();
    const auto& w=words[word];
    const auto prefix=w.roman.substr(0,w.roman.size()-(prediction ? 1 : 0));
    for (std::size_t i=0;i<prefix.size();++i) {
      Command c;
      Key(c)->set_key_code(static_cast<unsigned char>(prefix[i]));
      Send(c);
      Require(c.output().consumed(),"Prefix key was not consumed");
      if (!prediction && i+1==prefix.size())
        Require(Reading(c.output())==w.kana,"Unexpected reading before Space");
    }
    Command command;
    auto* key=Key(command);
    if (prediction) key->set_key_code(static_cast<unsigned char>(w.roman.back()));
    else key->set_special_key(KeyEvent::SPACE);
    auto* in=command.mutable_input();
    auto* ctx=in->mutable_context();
    ctx->set_input_field_type(Context::NORMAL);
    ctx->set_catj_left_clipped(false);
    ctx->set_catj_preceding_utf16le("");
    in->set_request_suggestion(true);
    in->set_id(id_);
    event=Trace{};
    const auto begin=Clock::now();
    const bool ok=server_.EvalCommand(&command);
    const auto end=Clock::now();
    const auto trace=event;
    const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(end-begin).count();
    Check(command,ok);
    Require(command.output().consumed(),"Final key was not consumed");
    if (prediction) Require(Reading(command.output())==w.kana,"Unexpected prediction reading");
    const Reason reason=Classify(trace,kib,prediction);
    return {round,pos,cycle,word,kib,prediction,elapsed,trace,reason};
  }

 private:
  static KeyEvent* Key(Command& c) {
    c.mutable_input()->set_type(Input::SEND_KEY);
    return c.mutable_input()->mutable_key();
  }
  void Reset() {
    Command c;
    c.mutable_input()->set_type(Input::SEND_COMMAND);
    c.mutable_input()->mutable_command()->set_type(SessionCommand::RESET_CONTEXT);
    Send(c);
  }
  static void Check(const Command& c,bool ok) {
    Require(ok && c.has_output() && c.output().error_code()==Output::SESSION_SUCCESS,
            "Session command failed, type="+std::to_string(c.input().type()));
  }
  void Send(Command& c) {
    if (id_) c.mutable_input()->set_id(id_);
    const bool ok=server_.EvalCommand(&c);
    Check(c,ok);
  }
  mozc::SessionHandler& server_;
  const Profile& profile_;
  std::uint64_t id_=0;
};

std::vector<Sample> Run(Plan p,const Profile& profile) {
  Config config=ConfigHandler::GetCopiedConfig();
  config.set_history_learning_level(Config::DEFAULT_HISTORY);
  config.set_catj_context_scope(Config::CATJ_CONTEXT_FIELD);
  config.set_catj_show_conversion_context(false);
  config.set_incognito_mode(false);
  config.set_preedit_method(Config::ROMAN);
  ConfigHandler::SetConfig(config);
  profile.Verify();
  auto engine=mozc::Engine::CreateEngine(std::make_unique<const mozc::oss::OssDataManager>());
  Require(engine.ok(),"Engine initialization failed");
  mozc::SessionHandler server(*std::move(engine));
  Runner runner(server,profile);
  std::vector<Sample> data;
  data.reserve(Samples(p)*8);
  for (int r=0;r<p.rounds;++r) for (int pos=0;pos<4;++pos) {
    const int kib=schedule[r%4][pos];
    std::cout << "Block " << (4*r+pos+1) << '/' << 4*p.rounds << "   " << kib << " KiB" << std::endl;
    runner.Seed(kib);
    for (int c=-p.warmups;c<p.cycles;++c) {
      for (int i=0;i<int(std::size(words));++i) {
        const auto [word, first] = OrderFor(p, r, c, i);
        for (bool pred : {first, !first}) {
          try {
            auto x=runner.Measure(r,pos,c,word,kib,pred);
            if (c>=0) data.push_back(x);
          } catch (const std::exception& e) {
            throw std::runtime_error(std::string(words[word].roman)+" / "+Mode(pred)+": "+e.what());
          }
        }
      }
    }
  }
  runner.Close();
  return data;
}

Plan Parse(int argc,char** argv) {
  Plan p;
  if (argc==2 && std::string_view(argv[1])=="--quick") return {1,1,1};
  for (int i=1;i<argc;++i) {
    const std::string_view opt(argv[i]);
    const auto equal=opt.find('=');
    Require(equal!=opt.npos,"Use --quick or --rounds=N --cycles=N --warmups=N");
    const auto name=opt.substr(0,equal);
    const auto value=opt.substr(equal+1);
    int n=0;
    const auto parsed=std::from_chars(value.data(),value.data()+value.size(),n);
    Require(parsed.ec==std::errc{} && parsed.ptr==value.data()+value.size() && n>0,"Invalid count");
    if (name=="--rounds" && n<=32 && n%4==0) p.rounds=n;
    else if (name=="--cycles" && n<=100) p.cycles=n;
    else if (name=="--warmups" && n<=20) p.warmups=n;
    else throw std::runtime_error("Use --rounds=4,8,...,32  --cycles=1..100  --warmups=1..20");
  }
  return p;
}

template<class Writer>
void Save(const fs::path& dir,const char* file,Writer writer) {
  std::ofstream out;
  out.exceptions(std::ios::badbit|std::ios::failbit);
  out.open(dir/file,std::ios::binary);
  writer(out);
  out.close();
}
int Main(int argc,char** argv) {
  if (argc==2 && std::string_view(argv[1])=="--help") {
    std::cout << "CatjHistoryBench [--quick] | [--rounds=4 --cycles=8 --warmups=2]\n";
    return 0;
  }
  const auto plan=Parse(argc,argv);
  auto meta=Metadata(plan);
  const auto dir=Fresh(fs::current_path(),"CatjResults-");
  std::cout << "Output: " << Utf8(dir) << std::endl;
  Profile profile;
  std::string log="--log_dir="+Utf8(dir);
  char prog[]="CatjHistoryBench";
  char* args[]={prog,log.data(),nullptr};
  char** av=args;
  int ac=2;
  mozc::InitMozc(prog,&ac,&av);
  profile.Verify();
  const auto data=Run(plan,profile);
  const auto rows=Summarize(data,plan);
  meta+="power at end = "+Power()+"\n";
  Save(dir,"samples.csv",[&](auto& f){Raw(f,data);});
  Save(dir,"summary.csv",[&](auto& f){Summary(f,rows);});
  Save(dir,"environment.txt",[&](auto& f){f << meta;});
  Save(dir,"report.html",[&](auto& f){Report(f,rows,meta);});
  std::cout << "mode   KiB   N    p50_ms    p95_ms    AI%    fallback%   deadline%\n";
  for (const auto& s : rows)
    std::cout << Mode(s.prediction) << ' ' << s.kib << "   " << s.n << std::fixed << std::setprecision(3)
              << "   " << s.p50 << "   " << s.p95 << "   " << s.Percent(s.counts[AI])
              << "   " << s.Percent(s.n-s.counts[AI]) << "   " << s.Percent(s.counts[Deadline]) << '\n';
  std::cout << "Completed: " << Utf8(dir/"report.html") << '\n';
  return 0;
}
}  // namespace catj_bench
int main(int argc,char** argv) {
  try { return catj_bench::Main(argc,argv); }
  catch (const std::exception& e) {
    std::cerr << "FAILED - no valid benchmark. " << e.what() << '\n';
    return 1;
  }
}
