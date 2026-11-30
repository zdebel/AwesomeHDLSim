#include <catch2/catch_test_macros.hpp>
#include <sstream>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/time.h"
#include "awesomehdlsim/value.h"
#include "awesomehdlsim/vcd.h"

using namespace ahs;

TEST_CASE("values mask unused bits and convert to binary") {
  CHECK(Value(4, 0x1f).to_uint64() == 0xf);
  CHECK(Value(4, 5).to_binary() == "0101");
  Value wide(40, 0x12'3456789aULL);
  CHECK(wide.size() == 2);
  CHECK(wide.to_uint64() == 0x12'3456789aULL);
  const std::uint32_t dirty[] = {0xffffffffu};
  CHECK(Value::from_chunks(3, dirty) == Value(3, 7));
  CHECK_FALSE(Value(3, 7) == Value(4, 7));
}

TEST_CASE("value parts can be inserted at any bit offset") {
  Value v(40);
  const std::uint32_t part[] = {0xabu};
  v.insert(28, part, 8);
  CHECK(v.to_uint64() == 0xab0000000ULL);
}

TEST_CASE("times parse and format") {
  CHECK(parse_time("1ns") == 1'000'000);
  CHECK(parse_time("1.5us") == 1'500 * kNanosecond);
  CHECK(parse_time("0s") == 0);
  CHECK(format_time(1'500 * kNanosecond) == "1500 ns");
  CHECK(format_time(kMillisecond) == "1 ms");
  CHECK(format_time(0) == "0 fs");
  for (const char* bad : {"", "1", "ns", "-1ns", "1 ns", "1xs", "1e30s", "nanms"})
    CHECK_THROWS_AS(parse_time(bad), Error);
}

TEST_CASE("signal patterns") {
  CHECK(matches_pattern("top.*", "top.u.q"));
  CHECK(matches_pattern("*.q", "top.u.q"));
  CHECK(matches_pattern("top.u?.q", "top.u1.q"));
  CHECK(matches_pattern("top.g[0].q", "top.g[0].q"));
  CHECK_FALSE(matches_pattern("top.q", "top.q2"));
  CHECK_FALSE(matches_pattern("top.*.q", "top.q"));
}

TEST_CASE("VCD output has scopes and records only changes") {
  std::ostringstream out;
  VcdWriter vcd(out);
  vcd.add("top.u.q", 4);
  vcd.add("top.clk", 1);
  vcd.sample(0, {Value(4, 0), Value(1, 0)});
  vcd.sample(5, {Value(4, 0), Value(1, 0)});
  vcd.sample(10, {Value(4, 1), Value(1, 1)});
  vcd.finish(20);
  CHECK(out.str() ==
        "$timescale 1 fs $end\n"
        "$scope module top $end\n"
        "$var wire 1 \" clk $end\n"
        "$scope module u $end\n"
        "$var wire 4 ! q $end\n"
        "$upscope $end\n"
        "$upscope $end\n"
        "$enddefinitions $end\n"
        "#0\n$dumpvars\nb0000 !\n0\"\n$end\n"
        "#10\nb0001 !\n1\"\n"
        "#20\n");
  CHECK_THROWS_AS(vcd.add("top.late", 1), Error);
}
