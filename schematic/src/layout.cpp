// The classic layered method:
//   1. assign every block to a column so that signals mostly run to the right,
//   2. order the blocks of each column to reduce crossings,
//   3. choose heights close to those of connected ports,
//   4. route every net through the channels between columns, one vertical track
//      per net and channel.
// A net passing through a column gets a row of its own there (a "via"), so wires
// never cross a block. Feedback is routed the same way, just leftwards.
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <tuple>

#include "awesomehdlsim/schematic_layout.h"

namespace ahs::schematic {

namespace {

constexpr double kHuge = std::numeric_limits<double>::max() / 4;
constexpr double kViaHeight = 8;
// Horizontal wires closer than this look like one.
constexpr double kSameHeight = 3;

// Joins the pieces of a wire that continue one another, so that each straight
// stretch is drawn once.
void merge_lines(Wire& wire) {
  struct Stretch {
    bool vertical;
    double at, from, to;
  };
  std::vector<Stretch> stretches;
  for (const Line& l : wire.lines) {
    const bool vertical = l.from.x == l.to.x && l.from.y != l.to.y;
    const double a = vertical ? l.from.y : l.from.x, b = vertical ? l.to.y : l.to.x;
    stretches.push_back(
        {vertical, vertical ? l.from.x : l.from.y, std::min(a, b), std::max(a, b)});
  }
  std::sort(stretches.begin(), stretches.end(), [](const Stretch& a, const Stretch& b) {
    return std::tie(a.vertical, a.at, a.from) < std::tie(b.vertical, b.at, b.from);
  });
  wire.lines.clear();
  for (std::size_t i = 0; i < stretches.size();) {
    Stretch s = stretches[i];
    for (++i; i < stretches.size() && stretches[i].vertical == s.vertical &&
              stretches[i].at == s.at && stretches[i].from <= s.to + 0.001;
         ++i)
      s.to = std::max(s.to, stretches[i].to);
    if (s.vertical)
      wire.lines.push_back({{s.at, s.from}, {s.at, s.to}});
    else
      wire.lines.push_back({{s.from, s.at}, {s.to, s.at}});
  }
}

double text_width(const std::string& text, const Style& style) {
  // Counts characters, not bytes, of UTF-8.
  std::size_t n = 0;
  for (unsigned char c : text) n += (c & 0xc0) != 0x80;
  return static_cast<double>(n) * style.char_width;
}

PlacedNode size_of(const Node& node, const Style& style) {
  PlacedNode placed;
  std::size_t inputs = 0, outputs = 0;
  double left = 0, right = 0;
  for (const Port& p : node.ports) {
    (p.output ? outputs : inputs)++;
    double& side = p.output ? right : left;
    side = std::max(side, text_width(p.name, style));
  }
  const bool simple = node.kind == NodeKind::Input || node.kind == NodeKind::Output ||
                      node.kind == NodeKind::Constant;
  if (simple) {
    placed.box = {0, 0, std::max(40.0, text_width(node.label, style) + 20), style.port_pitch};
    placed.ports.assign(node.ports.size(), {});
    for (std::size_t i = 0; i < node.ports.size(); ++i)
      placed.ports[i] = {node.ports[i].output ? placed.box.width : 0, style.port_pitch / 2};
    return placed;
  }
  double title = text_width(node.label, style);
  if (node.kind == NodeKind::Instance) title = std::max(title, text_width(node.name, style));
  const double width = std::max({56.0, title + 20, left + right + 28});
  // Instances show their name and their module.
  const double header = node.kind == NodeKind::Instance ? style.header * 1.6 : style.header;
  const double rows = static_cast<double>(std::max<std::size_t>({inputs, outputs, 1}));
  placed.box = {0, 0, width, header + rows * style.port_pitch + 4};
  std::size_t in = 0, out = 0;
  for (const Port& p : node.ports) {
    const auto row = static_cast<double>(p.output ? out++ : in++);
    placed.ports.push_back(
        {p.output ? width : 0, header + row * style.port_pitch + style.port_pitch / 2});
  }
  return placed;
}

// Something occupying a row of a column: a block, or a net passing through.
struct Item {
  std::size_t layer = 0;
  double height = 0;
  double y = 0;
  bool via = false;
  std::size_t index = 0;  // node or net
};

// A place where a net meets a channel.
struct Attachment {
  std::size_t item;
  double offset;  // below the top of the item
  bool from_left;  // the wire arrives from the column left of the channel
  double edge;     // for blocks: the x offset of the port within the block
};

class Router {
 public:
  Router(const Graph& graph, const Style& style) : graph_(graph), style_(style) {}

  Layout run() {
    result_.nodes.reserve(graph_.nodes.size());
    for (const Node& n : graph_.nodes) result_.nodes.push_back(size_of(n, style_));
    result_.wires.resize(graph_.nets.size());
    if (graph_.nodes.empty()) return std::move(result_);
    assign_layers();
    build_items();
    order_layers();
    assign_heights();
    separate_conflicts();
    place_and_route();
    return std::move(result_);
  }

 private:
  void assign_layers() {
    const std::size_t n = graph_.nodes.size();
    std::vector<std::vector<std::size_t>> next(n);
    for (const Net& net : graph_.nets)
      for (const Sink& s : net.sinks) next[net.driver.node].push_back(s.terminal.node);

    // Depth first from the inputs; edges back to a block on the path are
    // feedback and do not count.
    std::vector<int> state(n, 0);
    std::vector<std::size_t> order;
    std::vector<std::vector<std::size_t>> forward(n);
    std::vector<std::size_t> roots(n);
    std::iota(roots.begin(), roots.end(), 0);
    std::stable_sort(roots.begin(), roots.end(), [&](std::size_t a, std::size_t b) {
      return (graph_.nodes[a].kind == NodeKind::Input) >
             (graph_.nodes[b].kind == NodeKind::Input);
    });
    for (std::size_t root : roots) {
      if (state[root]) continue;
      std::vector<std::pair<std::size_t, std::size_t>> stack{{root, 0}};
      state[root] = 1;
      while (!stack.empty()) {
        auto& [node, edge] = stack.back();
        if (edge == next[node].size()) {
          state[node] = 2;
          order.push_back(node);
          stack.pop_back();
          continue;
        }
        const std::size_t to = next[node][edge++];
        if (state[to] == 1) continue;  // feedback
        forward[node].push_back(to);
        if (!state[to]) {
          state[to] = 1;
          stack.push_back({to, 0});
        }
      }
    }
    // Longest path, in topological order.
    layer_.assign(n, 0);
    for (auto it = order.rbegin(); it != order.rend(); ++it)
      for (std::size_t to : forward[*it]) layer_[to] = std::max(layer_[to], layer_[*it] + 1);

    std::size_t last = 0;
    for (std::size_t i = 0; i < n; ++i) {
      if (graph_.nodes[i].kind == NodeKind::Input) layer_[i] = 0;
      last = std::max(last, layer_[i]);
    }
    for (std::size_t i = 0; i < n; ++i)
      if (graph_.nodes[i].kind == NodeKind::Output) layer_[i] = std::max<std::size_t>(last, 1);
    // Constants stand next to what reads them.
    for (const Net& net : graph_.nets) {
      if (graph_.nodes[net.driver.node].kind != NodeKind::Constant || net.sinks.empty()) continue;
      std::size_t nearest = std::numeric_limits<std::size_t>::max();
      for (const Sink& s : net.sinks) nearest = std::min(nearest, layer_[s.terminal.node]);
      layer_[net.driver.node] = nearest ? nearest - 1 : 0;
    }
    layers_ = *std::max_element(layer_.begin(), layer_.end()) + 1;
  }

  // Channel c lies between columns c - 1 and c; there is one on each outer side.
  void build_items() {
    columns_.resize(layers_);
    for (std::size_t i = 0; i < graph_.nodes.size(); ++i) {
      items_.push_back({layer_[i], result_.nodes[i].box.height, 0, false, i});
      columns_[layer_[i]].push_back(i);
    }
    channels_.resize(layers_ + 1);
    for (std::size_t n = 0; n < graph_.nets.size(); ++n) {
      const Net& net = graph_.nets[n];
      if (net.sinks.empty()) continue;
      // The channels the net runs through: right of its driver, left of its sinks.
      const std::size_t source = layer_[net.driver.node] + 1;
      std::size_t low = source, high = source;
      for (const Sink& s : net.sinks) {
        low = std::min(low, layer_[s.terminal.node]);
        high = std::max(high, layer_[s.terminal.node]);
      }
      auto port = [&](const Terminal& t) { return result_.nodes[t.node].ports[t.port]; };
      channels_[source].push_back(
          {n, {{net.driver.node, port(net.driver).y, true, port(net.driver).x}}});
      auto in_channel = [&](std::size_t c) -> std::vector<Attachment>& {
        for (auto& entry : channels_[c])
          if (entry.net == n) return entry.attachments;
        channels_[c].push_back({n, {}});
        return channels_[c].back().attachments;
      };
      for (const Sink& s : net.sinks)
        in_channel(layer_[s.terminal.node])
            .push_back({s.terminal.node, port(s.terminal).y, false, port(s.terminal).x});
      // A via in every column between the first and the last of those channels.
      for (std::size_t column = low; column < high; ++column) {
        const std::size_t via = items_.size();
        items_.push_back({column, kViaHeight, 0, true, n});
        columns_[column].push_back(via);
        // The column is right of channel `column` and left of the next one.
        in_channel(column).push_back({via, kViaHeight / 2, false, 0});
        in_channel(column + 1).push_back({via, kViaHeight / 2, true, 0});
      }
    }
  }

  // For every item, the items it is wired to in the column before or after.
  std::vector<std::vector<std::pair<std::size_t, double>>> neighbours(bool leftward) const {
    std::vector<std::vector<std::pair<std::size_t, double>>> result(items_.size());
    for (const auto& channel : channels_)
      for (const auto& entry : channel)
        for (const Attachment& a : entry.attachments)
          for (const Attachment& b : entry.attachments)
            if (a.from_left != leftward && b.from_left == leftward)
              // Seen from a: the other end and the height difference of the ports.
              result[a.item].push_back({b.item, b.offset - a.offset});
    return result;
  }

  void order_layers() {
    const auto before = neighbours(true), after = neighbours(false);
    std::vector<double> position(items_.size());
    auto renumber = [&](const std::vector<std::size_t>& column) {
      for (std::size_t i = 0; i < column.size(); ++i)
        position[column[i]] = static_cast<double>(i);
    };
    for (const auto& column : columns_) renumber(column);
    constexpr int kSweeps = 8;
    for (int sweep = 0; sweep < kSweeps; ++sweep) {
      const bool forward = sweep % 2 == 0;
      const auto& links = forward ? before : after;
      for (std::size_t k = 0; k < layers_; ++k) {
        auto& column = columns_[forward ? k : layers_ - 1 - k];
        std::vector<double> wanted(items_.size());
        for (std::size_t item : column) {
          double sum = 0;
          for (const auto& [other, dy] : links[item]) sum += position[other] + dy * 1e-3;
          wanted[item] = links[item].empty()
                             ? position[item]
                             : sum / static_cast<double>(links[item].size());
        }
        std::stable_sort(column.begin(), column.end(),
                         [&](std::size_t a, std::size_t b) { return wanted[a] < wanted[b]; });
        renumber(column);
      }
    }
  }

  double gap(std::size_t above, std::size_t below) const {
    return items_[above].via && items_[below].via ? style_.track_gap - kViaHeight + 2
                                                  : style_.node_gap;
  }

  void assign_heights() {
    for (const auto& column : columns_) {
      double y = 0;
      for (std::size_t i = 0; i < column.size(); ++i) {
        if (i) y += gap(column[i - 1], column[i]);
        items_[column[i]].y = y;
        y += items_[column[i]].height;
      }
    }
    const auto before = neighbours(true), after = neighbours(false);
    constexpr int kPasses = 12;
    for (int pass = 0; pass < kPasses; ++pass) {
      const bool forward = pass % 2 == 0;
      const auto& links = forward ? before : after;
      for (std::size_t k = 0; k < layers_; ++k) {
        const auto& column = columns_[forward ? k : layers_ - 1 - k];
        std::vector<double> wanted;
        for (std::size_t item : column) {
          std::vector<double> ys;
          for (const auto& [other, dy] : links[item]) ys.push_back(items_[other].y + dy);
          if (ys.empty()) {
            wanted.push_back(items_[item].y);
            continue;
          }
          std::nth_element(ys.begin(), ys.begin() + ys.size() / 2, ys.end());
          wanted.push_back(ys[ys.size() / 2]);
        }
        place_column(column, wanted);
      }
    }
    double top = kHuge;
    for (const Item& i : items_) top = std::min(top, i.y);
    for (Item& i : items_) i.y = std::round(i.y - top);
  }

  // Heights near the wanted ones that keep the order and the gaps: the mean of
  // pushing everything down and pushing everything up, both of which do.
  void place_column(const std::vector<std::size_t>& column, const std::vector<double>& wanted) {
    const std::size_t n = column.size();
    std::vector<double> down(n), up(n);
    for (std::size_t i = 0; i < n; ++i) {
      down[i] = wanted[i];
      if (i)
        down[i] = std::max(down[i], down[i - 1] + items_[column[i - 1]].height +
                                        gap(column[i - 1], column[i]));
    }
    for (std::size_t i = n; i-- > 0;) {
      up[i] = wanted[i];
      if (i + 1 < n)
        up[i] = std::min(up[i], up[i + 1] - items_[column[i]].height -
                                    gap(column[i], column[i + 1]));
    }
    for (std::size_t i = 0; i < n; ++i) items_[column[i]].y = (down[i] + up[i]) / 2;
  }

  double height_of(const Attachment& a) const { return items_[a.item].y + a.offset; }

  struct Entry {
    std::size_t net;
    std::vector<Attachment> attachments;
  };

  // A wire arriving in a channel from the left and one of another net arriving
  // from the right at the same height could end up drawn on top of each other.
  // Column by column, blocks move down until no such pair exists.
  void separate_conflicts() {
    for (std::size_t c = 1; c < layers_; ++c) {
      // The left side of channel c is final; the items of column c may move.
      std::vector<std::pair<std::size_t, double>> fixed;  // net, height
      std::map<std::size_t, std::vector<std::pair<std::size_t, double>>> moving;
      for (const Entry& entry : channels_[c])
        for (const Attachment& a : entry.attachments) {
          if (a.from_left)
            fixed.push_back({entry.net, height_of(a)});
          else
            moving[a.item].push_back({entry.net, a.offset});
        }
      const std::vector<std::size_t>& column = columns_[c];
      for (std::size_t k = 0; k < column.size(); ++k) {
        const std::size_t item = column[k];
        // As low as the block above forces it to be, no lower than needed.
        double least = 0;
        if (k) {
          const Item& above = items_[column[k - 1]];
          least = above.y + above.height + gap(column[k - 1], item);
        }
        double y = std::max(items_[item].y, least);
        const auto& mine = moving[item];
        auto clashes = [&] {
          for (const auto& [net, offset] : mine)
            for (const auto& [other, height] : fixed)
              if (net != other && std::abs(y + offset - height) < kSameHeight) return true;
          return false;
        };
        // A wire passing through goes straight on if there is room for it.
        if (items_[item].via) {
          for (const auto& [net, height] : fixed) {
            const double level = height - kViaHeight / 2;
            if (net != items_[item].index || level < least ||
                std::abs(level - y) > style_.port_pitch)
              continue;
            const double before = y;
            y = level;
            if (clashes()) y = before;
          }
        }
        while (clashes()) y += 1;
        items_[item].y = y;
      }
    }
  }

  // The distance from the left border of channel c to its first track: room for
  // the labels of the buses that start there.
  double lead(std::size_t c) const {
    double room = style_.channel_margin;
    for (const Entry& entry : channels_[c]) {
      const Net& net = graph_.nets[entry.net];
      if (net.width < 2 || layer_[net.driver.node] + 1 != c ||
          graph_.nodes[net.driver.node].kind == NodeKind::Constant)
        continue;
      const std::size_t digits = (net.width + 3) / 4;
      const std::size_t characters =
          std::min(style_.label_limit, std::to_string(net.width - 1).size() + 7 + digits);
      room = std::max(room, static_cast<double>(characters) * style_.char_width);
    }
    return room;
  }

  void place_and_route() {
    // Column widths, and a track for every net with a vertical run in a channel.
    std::vector<double> width(layers_, 0);
    for (std::size_t i = 0; i < graph_.nodes.size(); ++i)
      width[layer_[i]] = std::max(width[layer_[i]], result_.nodes[i].box.width);

    std::vector<std::vector<std::size_t>> track(channels_.size());
    std::vector<std::size_t> tracks(channels_.size(), 0);
    for (std::size_t c = 0; c < channels_.size(); ++c) track[c] = assign_tracks(c, tracks[c]);

    std::vector<double> column_x(layers_), channel_x(channels_.size()), first(channels_.size());
    double x = 0;
    for (std::size_t c = 0; c < channels_.size(); ++c) {
      channel_x[c] = x;
      first[c] = lead(c);
      const bool outer = c == 0 || c == layers_;
      if (!outer || tracks[c])
        x += first[c] + style_.channel_margin +
             style_.track_gap * static_cast<double>(tracks[c] ? tracks[c] - 1 : 0);
      if (c < layers_) {
        column_x[c] = x;
        x += width[c];
      }
    }
    result_.bounds = {0, 0, x, 0};
    for (std::size_t i = 0; i < graph_.nodes.size(); ++i) {
      PlacedNode& node = result_.nodes[i];
      const std::size_t l = layer_[i];
      // Inputs hug the wires on their right, outputs those on their left.
      double slack = width[l] - node.box.width;
      double shift = graph_.nodes[i].kind == NodeKind::Input ? slack
                     : graph_.nodes[i].kind == NodeKind::Output ? 0
                     : graph_.nodes[i].kind == NodeKind::Constant ? slack
                                                                  : std::round(slack / 2);
      node.box.x = column_x[l] + shift;
      node.box.y = items_[i].y;
      for (Point& p : node.ports) p = {p.x + node.box.x, p.y + node.box.y};
    }
    for (const Item& item : items_)
      result_.bounds.height = std::max(result_.bounds.height, item.y + item.height);

    // Wires.
    for (std::size_t c = 0; c < channels_.size(); ++c) {
      for (std::size_t e = 0; e < channels_[c].size(); ++e) {
        const Entry& entry = channels_[c][e];
        Wire& wire = result_.wires[entry.net];
        const double at = channel_x[c] + first[c] +
                          style_.track_gap * static_cast<double>(track[c][e]);
        double low = kHuge, high = -kHuge;
        for (const Attachment& a : entry.attachments) {
          const double y = height_of(a);
          low = std::min(low, y);
          high = std::max(high, y);
          double end;
          if (a.item < graph_.nodes.size())
            end = result_.nodes[a.item].box.x + a.edge;
          else  // a via begins or ends at the border of its column
            end = a.from_left ? column_x[items_[a.item].layer] + width[items_[a.item].layer]
                              : column_x[items_[a.item].layer];
          wire.lines.push_back({{end, y}, {at, y}});
        }
        if (high > low) wire.lines.push_back({{at, low}, {at, high}});
        add_junctions(wire, entry, at, low, high);
      }
    }
    for (std::size_t i = graph_.nodes.size(); i < items_.size(); ++i) {
      const Item& via = items_[i];
      const double y = via.y + kViaHeight / 2;
      result_.wires[via.index].lines.push_back(
          {{column_x[via.layer], y}, {column_x[via.layer] + width[via.layer], y}});
    }
    for (Wire& wire : result_.wires) merge_lines(wire);
  }

  std::vector<std::size_t> assign_tracks(std::size_t c, std::size_t& used) const {
    const std::vector<Entry>& channel = channels_[c];
    const std::size_t n = channel.size();
    std::vector<double> low(n, kHuge), high(n, -kHuge);
    for (std::size_t i = 0; i < n; ++i)
      for (const Attachment& a : channel[i].attachments) {
        low[i] = std::min(low[i], height_of(a));
        high[i] = std::max(high[i], height_of(a));
      }
    // Highest first, each into the leftmost track where its vertical run is free.
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return low[a] < low[b]; });
    std::vector<std::size_t> track(n, 0);
    std::vector<std::vector<std::size_t>> in_track;
    for (std::size_t net : order) {
      auto clashes = [&](std::size_t other) {
        return low[net] <= high[other] + kSameHeight && low[other] <= high[net] + kSameHeight;
      };
      std::size_t t = 0;
      while (t < in_track.size() && std::any_of(in_track[t].begin(), in_track[t].end(), clashes))
        ++t;
      if (t >= in_track.size()) in_track.resize(t + 1);
      in_track[t].push_back(net);
      track[net] = t;
    }
    used = in_track.size();
    return track;
  }

  void add_junctions(Wire& wire, const Entry& entry, double at, double low, double high) const {
    std::set<double> heights;
    for (const Attachment& a : entry.attachments) heights.insert(height_of(a));
    for (double y : heights) {
      int branches = (y > low) + (y < high);
      for (const Attachment& a : entry.attachments)
        if (height_of(a) == y) ++branches;
      if (branches >= 3) wire.junctions.push_back({at, y});
    }
  }

  const Graph& graph_;
  const Style& style_;
  Layout result_;
  std::vector<std::size_t> layer_;
  std::size_t layers_ = 0;
  std::vector<Item> items_;  // the nodes first, then the vias
  std::vector<std::vector<std::size_t>> columns_;
  std::vector<std::vector<Entry>> channels_;
};

// A direct orthogonal connection, for blocks the user has moved.
Wire route_directly(const Layout& placed, const Net& net, const Style& style) {
  Wire wire;
  const Point from = placed.nodes[net.driver.node].ports[net.driver.port];
  const double stub = style.channel_margin;
  auto line = [&](Point a, Point b) { wire.lines.push_back({a, b}); };
  for (const Sink& s : net.sinks) {
    const Point to = placed.nodes[s.terminal.node].ports[s.terminal.port];
    if (to.x >= from.x + 2 * stub) {
      const double middle = std::round((from.x + to.x) / 2);
      line(from, {middle, from.y});
      line({middle, from.y}, {middle, to.y});
      line({middle, to.y}, to);
    } else {
      // Leftwards: pass between the two blocks, or below if they overlap.
      const Rect& a = placed.nodes[net.driver.node].box;
      const Rect& b = placed.nodes[s.terminal.node].box;
      double between;
      if (a.bottom() < b.y)
        between = (a.bottom() + b.y) / 2;
      else if (b.bottom() < a.y)
        between = (b.bottom() + a.y) / 2;
      else
        between = std::max(a.bottom(), b.bottom()) + stub;
      line(from, {from.x + stub, from.y});
      line({from.x + stub, from.y}, {from.x + stub, between});
      line({from.x + stub, between}, {to.x - stub, between});
      line({to.x - stub, between}, {to.x - stub, to.y});
      line({to.x - stub, to.y}, to);
    }
  }
  return wire;
}

}  // namespace

Layout layout(const Graph& graph, const Style& style) { return Router(graph, style).run(); }

void move_node(const Graph& graph, Layout& placed, std::size_t node, Point to,
               const Style& style) {
  PlacedNode& n = placed.nodes.at(node);
  const double dx = to.x - n.box.x, dy = to.y - n.box.y;
  n.box.x = to.x;
  n.box.y = to.y;
  for (Point& p : n.ports) {
    p.x += dx;
    p.y += dy;
  }
  for (std::size_t i = 0; i < graph.nets.size(); ++i) {
    const Net& net = graph.nets[i];
    const bool touches =
        net.driver.node == node ||
        std::any_of(net.sinks.begin(), net.sinks.end(),
                    [&](const Sink& s) { return s.terminal.node == node; });
    if (touches) placed.wires[i] = route_directly(placed, net, style);
  }
  double left = kHuge, top = kHuge, right = -kHuge, bottom = -kHuge;
  auto include = [&](double x, double y) {
    left = std::min(left, x);
    top = std::min(top, y);
    right = std::max(right, x);
    bottom = std::max(bottom, y);
  };
  for (const PlacedNode& p : placed.nodes) {
    include(p.box.x, p.box.y);
    include(p.box.right(), p.box.bottom());
  }
  for (const Wire& w : placed.wires)
    for (const Line& l : w.lines) {
      include(l.from.x, l.from.y);
      include(l.to.x, l.to.y);
    }
  placed.bounds = {left, top, right - left, bottom - top};
}

}  // namespace ahs::schematic
