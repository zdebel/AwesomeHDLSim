#include <nlohmann/json.hpp>
#include <regex>

#include "internal.h"

namespace ahs {

std::string Diagnostic::to_string() const {
  std::string text;
  if (!file.empty()) {
    text += file.string() + ":";
    if (line) text += std::to_string(line) + ":";
    if (column) text += std::to_string(column) + ":";
    text += " ";
  }
  text += severity == Severity::Error ? "error: " : "warning: ";
  return text + message;
}

namespace detail {

namespace {

namespace fs = std::filesystem;

fs::path resolve(const fs::path& base, const std::string& file) {
  return (base / file).lexically_normal();
}

// Splits "file:line:column" or "file:line" from the right.
void set_location(Diagnostic& d, std::string location, const fs::path& base) {
  std::vector<int> numbers;
  while (numbers.size() < 2) {
    const std::size_t colon = location.rfind(':');
    if (colon == std::string::npos || colon + 1 == location.size() ||
        location.find_first_not_of("0123456789", colon + 1) != std::string::npos ||
        location.size() - colon > 9)
      break;
    numbers.push_back(std::stoi(location.substr(colon + 1)));
    location.erase(colon);
  }
  if (!numbers.empty()) d.line = numbers.back();
  if (numbers.size() == 2) d.column = numbers.front();
  if (!location.empty()) d.file = resolve(base, location);
}

}  // namespace

std::vector<Diagnostic> parse_slang_json(const std::string& json, const fs::path& base) {
  std::vector<Diagnostic> result;
  const nlohmann::json list = nlohmann::json::parse(json, nullptr, /*allow_exceptions=*/false);
  if (!list.is_array()) return result;
  for (const nlohmann::json& entry : list) {
    if (!entry.is_object()) continue;
    const std::string severity = entry.value("severity", std::string("error"));
    if (severity == "note") continue;
    Diagnostic d;
    d.severity =
        severity == "warning" ? Diagnostic::Severity::Warning : Diagnostic::Severity::Error;
    d.message = entry.value("message", std::string());
    set_location(d, entry.value("location", std::string()), base);
    result.push_back(std::move(d));
  }
  return result;
}

bool parse_diagnostic_line(const std::string& full_line, const fs::path& base,
                           Diagnostic& result) {
  // std::regex in libstdc++ recurses per character; tools can print huge lines.
  constexpr std::size_t kLongest = 4000;
  const std::string line = full_line.substr(0, kLongest);
  // GHDL and C++ compilers: file:line:column: [error:|warning:] message
  static const std::regex located(
      R"(^([^\s:][^:]*):(\d{1,8}):(\d{1,8}):\s*(?:(fatal error|error|warning|note):)?\s*(.*)$)");
  // slang through Yosys, and Yosys itself: file:line: ERROR: message
  static const std::regex yosys_located(R"(^(.+?):(\d{1,8}): (ERROR|Warning): (.*)$)");
  static const std::regex plain(R"(^(ERROR|error|Warning): (.*)$)");
  std::smatch m;
  result = Diagnostic();
  auto severity = [](const std::string& word) {
    return word == "warning" || word == "Warning" ? Diagnostic::Severity::Warning
                                                  : Diagnostic::Severity::Error;
  };
  if (std::regex_match(line, m, located)) {
    if (m[4] == "note") return false;
    result.file = resolve(base, m[1]);
    result.line = std::stoi(m[2]);
    result.column = std::stoi(m[3]);
    result.severity = severity(m[4]);
    result.message = m[5];
    return true;
  }
  if (std::regex_match(line, m, yosys_located)) {
    result.file = resolve(base, m[1]);
    result.line = std::stoi(m[2]);
    result.severity = severity(m[3]);
    result.message = m[4];
    return true;
  }
  if (std::regex_match(line, m, plain)) {
    result.severity = severity(m[1]);
    result.message = m[2];
    return true;
  }
  return false;
}

}  // namespace detail
}  // namespace ahs
