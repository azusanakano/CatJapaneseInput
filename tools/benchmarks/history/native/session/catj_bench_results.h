#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "engine/catj_bench_trace.h"

namespace catj_bench {
inline void Require(bool ok, const std::string& msg) {
  if (!ok) throw std::runtime_error(msg);
}
inline constexpr int sizes[] = {0, 8, 16, 32};
struct Word { std::string_view roman, kana; };
inline constexpr Word words[] = {{"kaitou","かいとう"}, {"hashi","はし"},
                                 {"ame","あめ"}, {"kami","かみ"}};
// The four rows form a balanced crossover. Each ordered pair of different
// sizes is adjacent once, and each size occupies each position once.
inline constexpr int schedule[][4] = {
    {0,8,32,16}, {8,16,0,32}, {16,32,8,0}, {32,0,16,8}};
struct Plan { int rounds=4, cycles=8, warmups=2; };
struct TrialOrder { int word; bool prediction_first; };
inline TrialOrder OrderFor(const Plan& p, int round, int cycle, int index) {
  const int word = (index + round + cycle + p.warmups) % int(std::size(words));
  // Alternate for each word across measured cycles, including odd-length
  // blocks. Using its rotating position here would always favor one mode.
  const int trial = round * p.cycles + cycle;
  return {word, (word + trial) % 2 == 0};
}
inline int Samples(const Plan& p) { return p.rounds * p.cycles * int(std::size(words)); }
inline std::int64_t BudgetUs(int kib) { return 2000 + 6000LL * kib / 32; }

inline std::string History(int kib) {
  Require(kib==0 || kib==8 || kib==16 || kib==32, "Unexpected history size");
  // Each 8 KiB block starts at a UTF-8 boundary. No NULs, truncated code
  // points or UTF-16 counts. All nonempty cases have the same most recent text.
  std::string out;
  for (int n=4-kib/8; n<4; ++n) {
    std::string block;
    const std::string tail = "雨が降ったので、紙に予定を書く。\n食卓には箸を置いた。\n冷凍庫から魚を出したので、これから解凍";
    for (int i=0;;++i) {
      const std::string line = "記録" + std::to_string(n*1000+i) +
        "　PCの動作と変換候補を確認。次の作業を日誌に記入した。🐈\n";
      if (block.size()+line.size()+tail.size()>8192) break;
      block += line;
    }
    block.append(8192-block.size()-tail.size(), ' ');
    out += block + tail;
  }
  Require(out.size()==std::size_t(kib)*1024, "UTF-8 length mismatch");
  return out;
}

enum Reason { AI, Empty, Deadline, Busy, NoPair, NotEntered, InvalidScore, PrepareFailed, ReasonCount };
inline constexpr const char* names[] = {"ai","empty_history","deadline","lock_busy",
    "no_comparable_pair","not_entered","invalid_score","prepare_failed"};
static_assert(std::size(names)==ReasonCount);
inline Reason Classify(const Trace& t, int kib, bool prediction) {
  Require(t.snapshots==1 && t.bytes==std::size_t(kib)*1024, "Wrong history snapshot count or byte length");
  const bool unscored = !t.prepared && !t.compared && !t.promoted && !t.expired && !t.nonfinite;
  if (!t.entries || t.busy) {
    Require(!t.used_bytes && !t.budget_us && unscored, "Unexpected scoring without a lock");
  }
  if (t.entries==0) {
    Require(prediction, "Manual conversion did not reach the Catj engine");
    Require(!t.segments && !t.candidates && !t.model && !t.busy, "Unexpected state before engine entry");
    return NotEntered;
  }
  Require(t.entries==1 && t.prediction==prediction && t.normal, "Wrong engine path or field");
  Require(t.segments==1 && !t.has_text, "Expected one segment and no live context");
  Require(t.model, "No trained model for this mode. Check dictionary SHA-256 / model load");
  if (t.busy) return Busy;
  if (prediction && kib && t.candidates < 2 && !t.used_bytes) {
    Require(t.budget_us==BudgetUs(0) && unscored, "Unexpected single-candidate path");
    return NoPair;
  }
  Require(t.budget_us==BudgetUs(kib) && t.used_bytes==t.bytes, "Unexpected budget or unused history");
  if (kib==0) {
    Require(unscored, "Unexpected scoring at 0 KiB");
    return Empty;
  }
  // The last deadline gate can fail AFTER compared_segment is set.
  Require(!t.promoted || (t.compared && !t.expired), "Inconsistent promotion trace");
  if (t.expired) return Deadline;
  if (!t.prepared) return PrepareFailed;  // Recurrence alone is not INT8.
  if (t.nonfinite) return InvalidScore;
  return t.compared ? AI : NoPair;        // Promotion is optional.
}
struct Sample {
  int round, position, cycle, word, kib;
  bool prediction;
  std::int64_t ns;
  Trace t;
  Reason reason;
};
struct Stats {
  int kib=0, n=0, promoted=0;
  bool prediction=false;
  std::array<int,ReasonCount> counts{};
  double mean=0, p50=0, p95=0, p99=0, maximum=0;
  double Percent(int count) const { return 100.0*count/n; }
  int Failures() const { return counts[Deadline]+counts[Busy]+counts[InvalidScore]+counts[PrepareFailed]; }
};
inline std::vector<Stats> Summarize(const std::vector<Sample>& data, Plan plan) {
  const int expected = Samples(plan);
  Require(expected>0 && data.size()==std::size_t(expected)*8, "Incomplete sample set");
  std::vector<Stats> rows;
  for (bool pred : {true,false}) for (int kib : sizes) {
    Stats s;
    s.prediction=pred;
    s.kib=kib;
    std::vector<std::int64_t> values;
    std::vector<bool> seen(expected);
    for (const auto& x : data) {
      if (x.prediction!=pred || x.kib!=kib) continue;
      Require(x.round>=0 && x.round<plan.rounds && x.position>=0 && x.position<4 &&
              schedule[x.round%4][x.position]==kib && x.cycle>=0 && x.cycle<plan.cycles &&
              x.word>=0 && x.word<int(std::size(words)) && x.ns>=0, "Invalid sample");
      const int id=(x.round*plan.cycles+x.cycle)*int(std::size(words))+x.word;
      Require(!seen[id] && x.reason==Classify(x.t,kib,pred), "Duplicate or inconsistent sample");
      seen[id]=true;
      values.push_back(x.ns);
      ++s.counts[x.reason];
      s.promoted+=x.t.promoted;
    }
    s.n=int(values.size());
    Require(s.n==expected && s.counts[NotEntered]!=s.n, "Incomplete group or no scoring path observed");
    std::sort(values.begin(),values.end());
    auto q = [&](int percent){ return values[(values.size()*percent+99)/100-1]/1e6; };
    s.p50=q(50); s.p95=q(95); s.p99=q(99); s.maximum=q(100);
    s.mean=std::accumulate(values.begin(),values.end(),0.0)/s.n/1e6;
    rows.push_back(s);
  }
  return rows;
}
inline const char* Mode(bool prediction) { return prediction ? "prediction" : "conversion"; }
inline void Raw(std::ostream& f, const std::vector<Sample>& data) {
  f << "seq,round,position,cycle,case,mode,history_kib,snapshot_bytes,used_bytes,observed_budget_us,"
       "response_ns,reason,ai_applied,fallback,entered,model_ready,history_prepared,compared,promoted,"
       "deadline_hit,lock_busy,nonfinite,segment_count,candidates\n";
  int index=0;
  for (const auto& x : data) {
    const auto& t=x.t;
    f << ++index << ',' << x.round+1 << ',' << x.position+1 << ',' << x.cycle+1 << ','
      << words[x.word].roman << ',' << Mode(x.prediction) << ',' << x.kib << ',' << t.bytes << ','
      << t.used_bytes << ',' << t.budget_us << ',' << x.ns << ',' << names[x.reason] << ','
      << (x.reason==AI) << ',' << (x.reason!=AI) << ',' << t.entries << ',' << t.model << ','
      << t.prepared << ',' << t.compared << ',' << t.promoted << ',' << t.expired << ','
      << t.busy << ',' << t.nonfinite << ',' << t.segments << ',' << t.candidates << '\n';
  }
}
inline void Summary(std::ostream& f, const std::vector<Stats>& rows) {
  f << "mode,history_kib,n,nominal_budget_ms,mean_ms,p50_ms,p95_ms,p99_ms,max_ms,delta_p95_ms_vs_0,"
       "ai_pct,fallback_pct,technical_fallback_pct,deadline_pct,promoted_pct,fallback_n,promoted_n";
  for (auto name : names) f << ',' << name << "_n";
  f << '\n' << std::fixed << std::setprecision(6);
  double base=0;
  for (const auto& s : rows) {
    if (!s.kib) base=s.p95;
    f << Mode(s.prediction) << ',' << s.kib << ',' << s.n << ',' << BudgetUs(s.kib)/1000.0 << ','
      << s.mean << ',' << s.p50 << ',' << s.p95 << ',' << s.p99 << ',' << s.maximum << ',' << s.p95-base
      << ',' << s.Percent(s.counts[AI]) << ',' << s.Percent(s.n-s.counts[AI])
      << ',' << s.Percent(s.Failures()) << ',' << s.Percent(s.counts[Deadline])
      << ',' << s.Percent(s.promoted) << ',' << s.n-s.counts[AI] << ',' << s.promoted;
    for (int v : s.counts) f << ',' << v;
    f << '\n';
  }
}
}  // namespace catj_bench
