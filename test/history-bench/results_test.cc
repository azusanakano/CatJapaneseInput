// Portable, deterministic unit tests with synthetic traces. No Windows timings.
#include <iostream>

#include "session/catj_bench_html.h"

using namespace catj_bench;

int checks = 0;
void Test(bool ok) {
  Require(ok, "Failure at test " + std::to_string(checks + 1));
  ++checks;
}
template <class F>
void Reject(F f) {
  try {
    f();
  } catch (const std::runtime_error&) {
    Test(true);
    return;
  }
  Test(false);
}
Trace Make(int kib, bool pred) {
  Trace t{};
  t.snapshots = t.entries = t.segments = 1;
  t.candidates = 2;
  t.prediction = pred;
  t.bytes = t.used_bytes = kib * 1024;
  t.budget_us = BudgetUs(kib);
  t.normal = t.model = true;
  t.prepared = t.compared = (kib > 0);
  return t;
}
int main(int argc, char** argv) try {
  Test(History(0).empty());
  Test(History(8).size() == 8192 && History(16).size() == 16384 &&
       History(32).size() == 32768);
  Test(History(32).ends_with(History(16)) && History(16).ends_with(History(8)));
  Test(BudgetUs(0) == 2000 && BudgetUs(8) == 3500 && BudgetUs(16) == 5000 &&
       BudgetUs(32) == 8000);
  Reject([] { History(7); });
  Test(Classify(Make(0, true), 0, true) == Empty);
  auto single = Make(32, true);
  single.candidates = 1;
  single.used_bytes = 0;
  single.budget_us = BudgetUs(0);
  single.prepared = single.compared = false;
  Test(Classify(single, 32, true) == NoPair);
  single.candidates = 2;
  Reject([&] { Classify(single, 32, true); });
  auto t = Make(8, false);
  Test(Classify(t, 8, false) == AI);  // stable top
  t.promoted = true;
  Test(Classify(t, 8, false) == AI);
  t.promoted = false;
  t.expired = true;
  Test(Classify(t, 8, false) == Deadline);  // after compared_segment
  t.expired = false;
  t.busy = true;
  t.budget_us = 0;
  t.used_bytes = 0;
  Reject([&] { Classify(t, 8, false); });  // A busy engine cannot have compared candidates.
  t.prepared = t.compared = false;
  Test(Classify(t, 8, false) == Busy);
  t = Make(8, false);
  t.prepared = false;
  Test(Classify(t, 8, false) == PrepareFailed);
  t = Make(8, false);
  t.compared = false;
  Test(Classify(t, 8, false) == NoPair);
  t.nonfinite = true;
  Test(Classify(t, 8, false) == InvalidScore);
  t = Trace{};
  t.snapshots = 1;
  t.bytes = 8192;
  Test(Classify(t, 8, true) == NotEntered);
  Reject([&] { Classify(t, 8, false); });
  t.candidates = 1;
  Reject([&] { Classify(t, 8, true); });
  Reject([] {
    auto e = Make(0, true);
    e.nonfinite = true;
    Classify(e, 0, true);
  });
  Reject([] { Classify(Make(8, true), 16, true); });
  Reject([] {
    auto e = Make(8, true);
    e.model = false;
    Classify(e, 8, true);
  });
  Reject([] {
    auto e = Make(8, true);
    e.segments = 2;
    Classify(e, 8, true);
  });
  Reject([] {
    auto e = Make(8, true);
    e.snapshots = 0;
    Classify(e, 8, true);
  });
  Reject([] {
    auto e = Make(8, true);
    ++e.budget_us;
    Classify(e, 8, true);
  });
  Reject([] {
    auto e = Make(8, true);
    e.used_bytes = 0;
    Classify(e, 8, true);
  });
  Reject([] { Classify(Make(8, false), 8, true); });
  Reject([] {
    auto e = Make(8, true);
    e.has_text = true;
    Classify(e, 8, true);
  });

  const Plan p{};
  Test(Samples(p) == 128);
  for (const Plan plan : {p, Plan{4, 3, 1}, Plan{8, 1, 3}}) {
    std::array<int, std::size(words)> first{};
    for (int r = 0; r < plan.rounds; ++r) {
      for (int c = -plan.warmups; c < plan.cycles; ++c) {
        std::array<bool, std::size(words)> seen{};
        for (int i = 0; i < int(std::size(words)); ++i) {
          const auto [word, prediction_first] = OrderFor(plan, r, c, i);
          Test(!seen.at(word));
          seen[word] = true;
          if (c >= 0 && prediction_first) ++first[word];
        }
      }
    }
    for (int count : first) Test(2 * count == plan.rounds * plan.cycles);
  }
  std::vector<Sample> samples;
  for (int r = 0; r < p.rounds; r++)
    for (int pos = 0; pos < 4; pos++) {
      const int kib = schedule[r][pos];
      for (int c = 0; c < p.cycles; c++)
        for (int w = 0; w < 4; w++)
          for (bool pred : {true, false}) {
            auto e = Make(kib, pred);
            if (kib > 0 && w == 0) {
              e.expired = true;
              e.compared = false;
            }
            if (kib > 0 && w == 2) e.promoted = true;
            if (kib == 8 && pred && w == 1 && r == 0 && c == 0) {
              e = Trace{};
              e.snapshots = 1;
              e.bytes = 8192;
            }
            if (kib > 0 && pred && w == 3) {
              e.candidates = 1;
              e.used_bytes = 0;
              e.budget_us = BudgetUs(0);
              e.prepared = e.compared = false;
            }
            // Large end-to-end latency does not imply an internal timeout.
            const int ms = (r * p.cycles + c) * 4 + w + 1 + kib;
            samples.push_back({r, pos, c, w, kib, pred, ms * 1'000'000LL, e,
                               Classify(e, kib, pred)});
          }
    }
  auto stats = Summarize(samples, p);
  Test(stats.size() == 8 && stats[4].prediction == false);
  Test(stats[0].p50 == 64 && stats[0].p95 == 122 && stats[0].p99 == 127 &&
       stats[0].mean == 64.5);
  Test(stats[0].maximum == 128 && stats[0].counts[Empty] == 128 &&
       stats[0].Failures() == 0);
  Test(stats[3].Percent(stats[3].counts[AI]) == 50 &&
       stats[3].counts[NoPair] == 32 &&
       stats[3].counts[Deadline] == 32);
  Test(stats[7].promoted == 32 && stats[7].Failures() == 32);
  auto dup = samples;
  dup[2] = dup[0];
  Reject([&] { Summarize(dup, p); });
  auto missing = samples;
  missing.pop_back();
  Reject([&] { Summarize(missing, p); });
  std::ostringstream raw, summary, html;
  Raw(raw, samples);
  Summary(summary, stats);
  Report(html, stats, "TEST ONLY <synthetic> & no PC results");
  Test(summary.str().find(
           "prediction,0,128,2.000000,64.500000,64.000000,122.000000") !=
       std::string::npos);
  Test(html.str().find("&lt;synthetic&gt; &amp;") != std::string::npos);
  Test(html.str().find("https:") == std::string::npos);
  if (argc == 2) {
    const std::filesystem::path dir = argv[1];
    Require(std::filesystem::create_directory(dir), "Use a new test folder");
    std::ofstream(dir / "summary.csv") << summary.str();
    std::ofstream(dir / "samples.csv") << raw.str();
    std::ofstream(dir / "report.html") << html.str();
    std::ofstream(dir / "environment.txt")
        << "Synthetic test only\nrounds = " << p.rounds
        << "   cycles/block = " << p.cycles << "   N/cell = " << Samples(p)
        << '\n';
  }
  std::cout << checks << " checks passed (synthetic)\n";
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
