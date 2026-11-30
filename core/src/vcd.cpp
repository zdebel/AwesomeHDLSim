#include "awesomehdlsim/vcd.h"

#include <algorithm>
#include <set>

#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

// Identifier codes are base-94 numbers over the printable characters.
std::string identifier(std::size_t n) {
  std::string code;
  do {
    code += static_cast<char>('!' + n % 94);
    n /= 94;
  } while (n);
  return code;
}

std::vector<std::string> split_path(const std::string& path) {
  std::vector<std::string> parts;
  std::size_t start = 0;
  for (std::size_t dot; (dot = path.find('.', start)) != std::string::npos; start = dot + 1)
    parts.push_back(path.substr(start, dot - start));
  parts.push_back(path.substr(start));
  return parts;
}

}  // namespace

std::size_t VcdWriter::add(const std::string& path, std::uint32_t width) {
  if (started_) throw Error("VCD variables must be declared before the first sample");
  variables_.push_back({path, width, identifier(variables_.size()), Value()});
  return variables_.size() - 1;
}

void VcdWriter::write_header() {
  struct Entry {
    std::vector<std::string> parts;
    const Variable* variable;
  };
  std::vector<Entry> entries;
  for (const Variable& v : variables_) entries.push_back({split_path(v.path), &v});
  // Variables of one scope become adjacent, so every scope is opened once.
  std::sort(entries.begin(), entries.end(),
            [](const Entry& a, const Entry& b) { return a.parts < b.parts; });

  out_ << "$timescale 1 fs $end\n";
  std::vector<std::string> open;
  for (const Entry& e : entries) {
    const std::size_t depth = e.parts.size() - 1;
    std::size_t common = 0;
    while (common < open.size() && common < depth && open[common] == e.parts[common]) ++common;
    while (open.size() > common) {
      out_ << "$upscope $end\n";
      open.pop_back();
    }
    while (open.size() < depth) {
      open.push_back(e.parts[open.size()]);
      out_ << "$scope module " << open.back() << " $end\n";
    }
    out_ << "$var wire " << e.variable->width << ' ' << e.variable->code << ' ' << e.parts.back()
         << " $end\n";
  }
  for (std::size_t i = 0; i < open.size(); ++i) out_ << "$upscope $end\n";
  out_ << "$enddefinitions $end\n";
}

void VcdWriter::write_value(const Variable& v) {
  if (v.width == 1)
    out_ << (v.last.bit(0) ? '1' : '0') << v.code << '\n';
  else
    out_ << 'b' << v.last.to_binary() << ' ' << v.code << '\n';
}

void VcdWriter::sample(Time time, const std::vector<Value>& values) {
  if (values.size() != variables_.size()) throw Error("VCD sample of the wrong size");
  if (!started_) {
    write_header();
    started_ = true;
    out_ << '#' << time << "\n$dumpvars\n";
    for (std::size_t i = 0; i < values.size(); ++i) {
      variables_[i].last = values[i];
      write_value(variables_[i]);
    }
    out_ << "$end\n";
    written_ = time;
    return;
  }
  if (time < written_) throw Error("VCD samples must not go back in time");
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (values[i] == variables_[i].last) continue;
    if (time != written_) {
      out_ << '#' << time << '\n';
      written_ = time;
    }
    variables_[i].last = values[i];
    write_value(variables_[i]);
  }
}

void VcdWriter::finish(Time end) {
  if (started_ && end > written_) {
    out_ << '#' << end << '\n';
    written_ = end;
  }
  out_.flush();
}

bool matches_pattern(const std::string& pattern, const std::string& text) {
  std::size_t p = 0, t = 0, star = std::string::npos, resume = 0;
  while (t < text.size()) {
    if (p < pattern.size() && pattern[p] == '*') {
      star = p++;
      resume = t;
    } else if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
      ++p;
      ++t;
    } else if (star != std::string::npos) {
      p = star + 1;
      t = ++resume;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

Tracer::Tracer(Simulator& simulator, std::ostream& out, const std::vector<std::string>& patterns)
    : simulator_(simulator), writer_(out) {
  const std::vector<Signal> all = simulator.signals();
  std::vector<bool> selected(all.size(), false);
  for (const std::string& pattern : patterns) {
    bool any = false;
    for (std::size_t i = 0; i < all.size(); ++i)
      if (matches_pattern(pattern, all[i].path)) selected[i] = any = true;
    if (!any) throw Error("trace pattern '" + pattern + "' matches no signal");
  }
  std::set<InstanceId> refresh;
  for (std::size_t i = 0; i < all.size(); ++i) {
    if (!selected[i]) continue;
    writer_.add(all[i].path, all[i].width);
    // Ports and external nets are always current; internal signals may not be.
    if (!all[i].is_port && !all[i].source) refresh.insert(all[i].instance);
    signals_.push_back(all[i]);
  }
  to_refresh_.assign(refresh.begin(), refresh.end());
  simulator.on_step([this](Time t) { sample(t); });
}

void Tracer::sample(Time time) {
  for (InstanceId id : to_refresh_) simulator_.refresh(id);
  std::vector<Value> values;
  values.reserve(signals_.size());
  for (const Signal& s : signals_) values.push_back(simulator_.read(s));
  writer_.sample(time, values);
}

void Tracer::finish() { writer_.finish(simulator_.now()); }

}  // namespace ahs
