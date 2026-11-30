// Layered layout of a schematic with orthogonal wires. Signals flow from left to
// right: module inputs in the first column, outputs in the last, inputs of a
// block on its left side. All coordinates are in the same arbitrary unit.
#pragma once
#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "awesomehdlsim/schematic.h"

namespace ahs::schematic {

struct Point {
  double x = 0, y = 0;
};

struct Rect {
  double x = 0, y = 0, width = 0, height = 0;
  double right() const { return x + width; }
  double bottom() const { return y + height; }
};

// Sizes the drawing must respect; the view draws text to match.
struct Style {
  double char_width = 7;
  double port_pitch = 18;
  double header = 22;       // height of the title of a block
  double node_gap = 20;     // vertical space between blocks
  double track_gap = 10;    // between parallel vertical wires
  double channel_margin = 16;
  // Wider buses are labelled "[31:0] 0x0123abcd" next to their driver; the
  // channel there makes room for up to this many characters.
  std::size_t label_limit = 22;
};

struct Line {
  Point from, to;
};

struct Wire {
  std::vector<Line> lines;  // each horizontal or vertical
  std::vector<Point> junctions;
};

struct PlacedNode {
  Rect box;
  std::vector<Point> ports;  // where wires attach, in the order of Node::ports
};

struct Layout {
  std::vector<PlacedNode> nodes;  // as Graph::nodes
  std::vector<Wire> wires;        // as Graph::nets
  Rect bounds;
};

Layout layout(const Graph& graph, const Style& style = {});

// Moves a block so that its top left corner is at `to`, and routes the wires
// attached to it again.
void move_node(const Graph& graph, Layout& layout, std::size_t node, Point to,
               const Style& style = {});

// Positions the user chose, per module and node name.
using Positions = std::map<std::string, std::map<std::string, Point>>;

// An absent or unreadable file gives no positions. Saving throws Error.
Positions load_positions(const std::filesystem::path& file);
void save_positions(const std::filesystem::path& file, const Positions& positions);

}  // namespace ahs::schematic
