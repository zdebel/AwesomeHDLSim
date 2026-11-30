#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/library.h"

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

TEST_CASE("a module library loads and describes its ports") {
  const auto library = ahs::ModuleLibrary::load(GOOD_LIBRARY);
  CHECK(library->name() == "buffer");
  CHECK(library->find_port("a") == 0);
  CHECK(library->find_port("y") == 1);
  CHECK(library->find_port("z") == -1);
}

TEST_CASE("unusable module libraries are rejected") {
  CHECK_THROWS_MATCHES(ahs::ModuleLibrary::load(OLD_ABI_LIBRARY), ahs::Error,
                       MessageMatches(ContainsSubstring("ABI version")));
  CHECK_THROWS_MATCHES(ahs::ModuleLibrary::load(NO_SYMBOL_LIBRARY), ahs::Error,
                       MessageMatches(ContainsSubstring("ahs_get_module")));
  CHECK_THROWS_AS(ahs::ModuleLibrary::load("/nonexistent.so"), ahs::Error);
  ahs::LibraryCache cache;
  CHECK_THROWS_AS(cache.load("/nonexistent.so"), ahs::Error);
}

TEST_CASE("the cache shares a library and lets go of unused ones") {
  ahs::LibraryCache cache;
  auto first = cache.load(GOOD_LIBRARY);
  auto second = cache.load(GOOD_LIBRARY);
  CHECK(first == second);
  CHECK(first.use_count() == 2);
  std::weak_ptr<ahs::ModuleLibrary> watch = first;
  first.reset();
  second.reset();
  CHECK(watch.expired());
  CHECK(cache.load(GOOD_LIBRARY)->name() == "buffer");
}
