// Loads blinky.so, creates an instance and toggles the clock for 100 cycles.
#include <cstdio>

#include "host.h"

int main() {
  spike::Library lib("blinky");
  spike::Single sim(lib);
  const int clk = sim.input("clk");
  const int rst = sim.input("rst");
  const int led = sim.output("led");

  sim.set(rst, 1);
  sim.set(clk, 0);
  sim.settle();
  sim.set(clk, 1);
  sim.settle();
  sim.set(rst, 0);

  int errors = 0;
  for (int cycle = 1; cycle <= 100; ++cycle) {
    sim.set(clk, 0);
    sim.settle();
    sim.set(clk, 1);
    sim.settle();
    const unsigned expected = (cycle >> 3) & 1;  // MSB of a 4-bit counter
    if (sim.get(led) != expected) ++errors;
    std::printf("cycle %3d  led %s\n", cycle, sim.get(led) ? "#" : ".");
  }
  if (errors) std::fprintf(stderr, "FAIL: %d wrong LED values\n", errors);
  return errors ? 1 : 0;
}
