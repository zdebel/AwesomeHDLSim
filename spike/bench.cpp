// Cycles per second of every design in every variant. Best of five runs.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "designs.h"

namespace {

using spike::Variant;

struct Design {
  const char* name;
  std::function<std::unique_ptr<spike::Sim>(Variant)> make;
  std::vector<const char*> data_inputs;  // driven with a new value every cycle
  const char* output;
};

struct Result {
  double cycles_per_s;
  uint32_t checksum;
};

Result run(const Design& design, Variant v) {
  using Clock = std::chrono::steady_clock;
  auto sim = design.make(v);
  const int clk = sim->input("clk");
  std::vector<int> inputs;
  for (const char* name : design.data_inputs) inputs.push_back(sim->input(name));
  const int out = sim->output(design.output);

  uint32_t state = 1;
  auto cycles = [&](int n, uint32_t& checksum) {
    for (int i = 0; i < n; ++i) {
      sim->set(clk, 0);
      for (int h : inputs) {
        state = state * 1664525u + 1013904223u;
        // "rst" stays low; other inputs take the top byte or the whole word.
        sim->set(h, design.data_inputs.size() > 1 ? state >> 24 : state);
      }
      sim->settle();
      sim->set(clk, 1);
      sim->settle();
      checksum = checksum * 31 + sim->get(out);
    }
  };

  double best = 0;
  uint32_t checksum = 0;
  for (int rep = 0; rep < 5; ++rep) {
    state = 1;
    if (rep) sim = nullptr;
    if (rep) {
      sim = design.make(v);
      sim->input("clk");
      for (const char* name : design.data_inputs) sim->input(name);
      sim->output(design.output);
    }
    checksum = 0;
    const int n = 200000;
    const auto start = Clock::now();
    cycles(n, checksum);
    const double s = std::chrono::duration<double>(Clock::now() - start).count();
    best = std::max(best, n / s);
  }
  return {best, checksum};
}

}  // namespace

int main() {
  const std::vector<Design> designs = {
      {"hier_top (2 counters)", spike::make_hier, {}, "q_b"},
      {"comb_top (2 adders)", spike::make_comb, {"a", "b"}, "out_q"},
      {"mixed_top (1 VHDL)", spike::make_mixed, {"button"}, "clean"},
      {"pipe_top ROUNDS=1", [](Variant v) { return spike::make_pipe(v, 1); }, {"d"}, "q"},
      {"pipe_top ROUNDS=16", [](Variant v) { return spike::make_pipe(v, 16); }, {"d"}, "q"},
  };
  int mismatches = 0;
  std::printf("| Design | flat, Mcycles/s | blackbox, Mcycles/s | scheduler, Mcycles/s | "
              "flat / blackbox | flat / scheduler |\n");
  std::printf("|---|---:|---:|---:|---:|---:|\n");
  for (const Design& d : designs) {
    const Result flat = run(d, Variant::Flat);
    const Result box = run(d, Variant::BlackBox);
    const Result sched = run(d, Variant::Scheduled);
    mismatches += (box.checksum != flat.checksum) + (sched.checksum != flat.checksum);
    std::printf("| %s | %.2f | %.2f | %.2f | %.1fx | %.1fx |\n", d.name,
                flat.cycles_per_s / 1e6, box.cycles_per_s / 1e6, sched.cycles_per_s / 1e6,
                flat.cycles_per_s / box.cycles_per_s, flat.cycles_per_s / sched.cycles_per_s);
  }
  if (mismatches) std::fprintf(stderr, "FAIL: %d checksum mismatches\n", mismatches);
  return mismatches ? 1 : 0;
}
