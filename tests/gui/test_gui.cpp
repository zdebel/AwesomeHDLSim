// The application driven through its public interface, normally off screen.
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QListWidget>
#include <QSpinBox>
#include <QTabWidget>
#include <QDir>
#include <QDockWidget>
#include <QPushButton>
#include <QElapsedTimer>
#include <QFile>
#include <QGraphicsItem>
#include <QGraphicsView>
#include <QMouseEvent>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>
#include <QTextBlock>
#include <QToolButton>

#include "app/main_window.h"

using namespace ahs::gui;
using ahs::RunState;

namespace {

void write(const QString& path, const QByteArray& content) {
  QDir().mkpath(QFileInfo(path).path());
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.write(content);
}

QByteArray read(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Measures the longest time the event loop did not run.
class Heartbeat : public QObject {
 public:
  Heartbeat() {
    connect(&timer_, &QTimer::timeout, this, [this] {
      longest_ = std::max(longest_, since_.restart());
      ++beats_;
    });
    since_.start();
    timer_.start(5);
  }
  qint64 longest() const { return std::max(longest_, since_.elapsed()); }
  int beats() const { return beats_; }

 private:
  QTimer timer_;
  QElapsedTimer since_;
  qint64 longest_ = 0;
  int beats_ = 0;
};

constexpr int kBuildTimeout = 120000;
// A frozen interface, as opposed to a busy test machine.
constexpr int kLongestPause = 300;

const char* const kBlinkyProject = R"({
  "top": "blinky",
  "sources": [{"path": "blinky.sv"}],
  "board": {
    "components": [
      {"id": "clk0", "type": "clock", "params": {"freq_hz": 50000000}},
      {"id": "rst0", "type": "reset", "params": {"duration": "50ns"}}
    ],
    "wires": [
      {"from": "clk0.out", "to": "blinky.clk"},
      {"from": "rst0.out", "to": "blinky.rst"}
    ]
  }
})";

// Adds lit LEDs and a switch, for the screenshot. Returns the id of the LEDs.
QString add_leds_and_switch(BoardPanel& board) {
  const QString bar = board.add_component("led_bar");
  const QString sw = board.add_component("switch", QPointF(20, 300));
  board.set_parameter(bar, "count", "8");
  board.set_parameter(bar, "color", "green");
  board.set_parameter(sw, "on", "true");
  for (const QString& other : board.component_ids())
    if (other != bar &&
        board.block(other)->sceneBoundingRect().intersects(board.block(bar)->sceneBoundingRect()))
      return QString();
  return board.connect_ends("counter.q", bar + ".in") ? bar : QString();
}

}  // namespace

class GuiTest : public QObject {
  Q_OBJECT

 private Q_SLOTS:
  void initTestCase() {
    QDir(WORK_DIR).removeRecursively();
    QVERIFY(QDir().mkpath(WORK_DIR));
    // Keep the user's settings out of the test, and the test out of them.
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       QStringLiteral(WORK_DIR "/settings"));
    QApplication::setOrganizationName(QStringLiteral("AwesomeHDLSimTest"));
    QApplication::setApplicationName(QStringLiteral("AwesomeHDLSimTest"));
  }

  void editorKeepsLineEndings() {
    const QString file = QStringLiteral(WORK_DIR "/crlf.sv");
    write(file, "module a;\r\nendmodule\r\n");
    CodeEditor editor;
    QString error;
    QVERIFY(editor.load(file, error));
    QCOMPARE(editor.toPlainText(), QStringLiteral("module a;\nendmodule\n"));
    editor.go_to(2, 4);
    QCOMPARE(editor.textCursor().blockNumber(), 1);
    QCOMPARE(editor.textCursor().positionInBlock(), 3);
    editor.go_to(99, 99);  // out of range: clamped
    QCOMPARE(editor.textCursor().blockNumber(), 2);
    editor.go_to(1);
    editor.insertPlainText(QStringLiteral("// x\n"));
    QVERIFY(editor.save(error));
    QCOMPARE(read(file), QByteArray("// x\r\nmodule a;\r\nendmodule\r\n"));
  }

  void editorProtectsFilesThatAreNotText() {
    const QString file = QStringLiteral(WORK_DIR "/latin1.sv");
    write(file, "// caf\xe9\n");
    CodeEditor editor;
    QString error;
    QVERIFY(editor.load(file, error));
    QVERIFY(editor.isReadOnly());
    QVERIFY(!error.isEmpty());
    QVERIFY(!editor.save(error));
    QVERIFY(!editor.load(QStringLiteral(WORK_DIR "/missing.sv"), error));
  }

  void unsavedChangesAreAsked() {
    const QString file = QStringLiteral(WORK_DIR "/ask.sv");
    write(file, "one\n");
    EditorTabs tabs;
    int asked = 0;
    SaveAnswer answer = SaveAnswer::Cancel;
    tabs.ask_to_save = [&](const QStringList&) {
      ++asked;
      return answer;
    };
    CodeEditor* e = tabs.open_file(file);
    QVERIFY(e);
    QCOMPARE(tabs.open_file(file), e);
    QCOMPARE(tabs.count(), 1);
    e->insertPlainText(QStringLiteral("two "));
    QVERIFY(tabs.tabText(0).endsWith('*'));
    QVERIFY(!tabs.close_all());
    QCOMPARE(tabs.count(), 1);
    answer = SaveAnswer::Discard;
    QVERIFY(tabs.close_tab(0));
    QCOMPARE(read(file), QByteArray("one\n"));
    tabs.open_file(file)->insertPlainText(QStringLiteral("two "));
    answer = SaveAnswer::Save;
    QVERIFY(tabs.close_all());
    QCOMPARE(read(file), QByteArray("two one\n"));
    QCOMPARE(asked, 3);
    QVERIFY(!tabs.open_file(QStringLiteral(WORK_DIR "/missing.sv")));
  }

  void projectsCanBeCreatedAndEdited() {
    MainWindow window;
    const QString project = QStringLiteral(WORK_DIR "/new/n.ahs.json");
    QDir().mkpath(QStringLiteral(WORK_DIR "/new"));
    QVERIFY(window.new_project(project));
    const QString source = QStringLiteral(WORK_DIR "/new/a.sv");
    write(source, "module a; endmodule\n");
    window.add_files({source});
    QCOMPARE(window.project_panel().findItems("a.sv", Qt::MatchRecursive).size(), 1);
    window.remove_file(source);
    QCOMPARE(window.project_panel().findItems("a.sv", Qt::MatchRecursive).size(), 0);
    QVERIFY(!window.open_project(QStringLiteral(WORK_DIR "/nothing.ahs.json")));
    QCOMPARE(window.project_file(), project);  // the old one stays open
    QCOMPARE(window.problems().topLevelItemCount(), 1);
    QVERIFY(window.close_project());
    QVERIFY(window.project_file().isEmpty());
  }

  void aBuildResultOfAnotherProjectIsIgnored() {
    if (!AHS_GUI_HDL_TESTS) QSKIP("needs the HDL toolchain");
    const QString dir = QStringLiteral(WORK_DIR "/switch");
    write(dir + "/blinky.ahs.json", kBlinkyProject);
    write(dir + "/blinky.sv", read(QStringLiteral(HDL_DIR "/blinky.sv")));
    write(dir + "/other.ahs.json", R"({"top": "nothing", "sources": []})");
    MainWindow window;
    QVERIFY(window.open_project(dir + "/blinky.ahs.json"));
    QSignalSpy finished(&window.builder(), &BuildController::finished);
    window.build();
    QVERIFY(window.open_project(dir + "/other.ahs.json"));
    QVERIFY(finished.wait(kBuildTimeout));
    QVERIFY(!window.simulation().loaded());
    QCOMPARE(window.problems().topLevelItemCount(), 0);
  }

  void aFailingSimulationIsReportedEveryTime() {
    if (!AHS_GUI_HDL_TESTS) QSKIP("needs the HDL toolchain");
    const QString dir = QStringLiteral(WORK_DIR "/loop");
    write(dir + "/loop_top.sv", read(QStringLiteral(HDL_DIR "/loop_top.sv")));
    write(dir + "/loop.ahs.json", R"({"top": "loop_top",
      "sources": [{"path": "loop_top.sv"}],
      "board": {
        "components": [{"id": "en", "type": "reset",
                        "params": {"duration": "50ns", "active_low": true}}],
        "wires": [{"from": "en.out", "to": "loop_top.en"}]}})");
    MainWindow window;
    QVERIFY(window.open_project(dir + "/loop.ahs.json"));
    QSignalSpy finished(&window.builder(), &BuildController::finished);
    for (int attempt = 0; attempt < 2; ++attempt) {
      window.build();
      QVERIFY(finished.wait(kBuildTimeout));
      QVERIFY(window.simulation().loaded());
      QCOMPARE(window.problems().topLevelItemCount(), 0);
      window.simulation().run();
      QTRY_VERIFY(window.simulation().state().state == RunState::Failed);
      QCOMPARE(window.problems().topLevelItemCount(), 1);
      QVERIFY(window.problems().topLevelItem(0)->text(1).contains("combinational loop"));
    }
  }

  void aFailingAssertionIsShownAndDoesNotCrash() {
    if (!AHS_GUI_HDL_TESTS) QSKIP("needs the HDL toolchain");
    const QString dir = QStringLiteral(WORK_DIR "/assert");
    write(dir + "/m.sv",
          "module m (input logic clk, output logic [3:0] q);\n"
          "  initial q = 0;\n"
          "  always_ff @(posedge clk) begin\n"
          "    q <= q + 1;\n"
          "    $display(\"count %0d\", q);\n"
          "    assert (q < 2);\n"
          "  end\n"
          "endmodule\n");
    write(dir + "/m.ahs.json", R"({"top": "m", "sources": [{"path": "m.sv"}],
      "board": {"components": [{"id": "c", "type": "clock", "params": {"freq_hz": 1000000}}],
                "wires": [{"from": "c.out", "to": "m.clk"}]}})");
    MainWindow window;
    QVERIFY(window.open_project(dir + "/m.ahs.json"));
    QSignalSpy finished(&window.builder(), &BuildController::finished);
    window.build();
    QVERIFY(finished.wait(kBuildTimeout));
    QVERIFY2(window.simulation().loaded(), qPrintable(window.log().toPlainText()));
    window.simulation().step_cycles(5);
    QTRY_COMPARE(window.problems().topLevelItemCount(), 3);
    QVERIFY(window.problems().topLevelItem(0)->text(1).contains("assertion failed"));
    QTRY_VERIFY(window.log().toPlainText().contains("] m: count 4"));
    QTRY_VERIFY(window.simulation().state().state == RunState::Paused);
  }

  void theSchematicShowsTheHierarchyWithLiveValues() {
    if (!AHS_GUI_HDL_TESTS) QSKIP("needs the HDL toolchain");
    const QString dir = QStringLiteral(WORK_DIR "/deep");
    for (const char* file : {"counter.sv", "deep_top.sv"})
      write(dir + "/" + file, read(QStringLiteral(HDL_DIR "/") + file));
    write(dir + "/deep.ahs.json", R"({"top": "deep_top",
      "sources": [{"path": "counter.sv"}, {"path": "deep_top.sv"}],
      "board": {
        "components": [
          {"id": "clk0", "type": "clock", "params": {"freq_hz": 50000000}},
          {"id": "rst0", "type": "reset", "params": {"duration": "50ns"}}],
        "wires": [{"from": "clk0.out", "to": "deep_top.clk"},
                  {"from": "rst0.out", "to": "deep_top.rst"}]}})");
    const QString layoutFile = dir + "/deep.ahs.layout.json";
    MainWindow window;
    window.resize(1400, 900);
    window.show();
    QVERIFY(window.open_project(dir + "/deep.ahs.json"));
    SchematicPanel& schematic = window.schematic();
    SimulationController& sim = window.simulation();
    QSignalSpy finished(&window.builder(), &BuildController::finished);
    window.build();
    QVERIFY(finished.wait(kBuildTimeout));
    QVERIFY2(sim.loaded(), qPrintable(window.log().toPlainText()));

    // --- The top level, with values. ---
    QCOMPARE(schematic.instance_path(), QStringLiteral("deep_top"));
    QVERIFY(schematic.node_item("u_x"));
    QVERIFY(schematic.node_item("u_y"));
    QVERIFY(schematic.node_item("clk"));
    sim.step_cycles(7);  // reset is released before the third rising edge
    QTRY_COMPARE(schematic.net_value("u_x", "low"), QStringLiteral("0x5"));
    QCOMPARE(schematic.net_value("clk"), QStringLiteral("1"));
    const QByteArray shot = qgetenv("AHS_GUI_SCREENSHOT");
    auto grab = [&](const char* suffix) {
      if (shot.isEmpty()) return;
      QTest::qWait(150);
      QString name = QString::fromLocal8Bit(shot);
      name.replace(".png", QString::fromLatin1(suffix) + ".png");
      QVERIFY(window.grab().save(name));
    };
    schematic.fit();
    grab("-top");

    // --- Down two levels and back through the breadcrumb. ---
    schematic.open_node("u_y");
    QCOMPARE(schematic.instance_path(), QStringLiteral("deep_top.u_y"));
    QTRY_COMPARE(schematic.net_value("u_c", "q"), QStringLiteral("0x5"));
    grab("-mid");
    schematic.open_node("u_c");
    QCOMPARE(schematic.instance_path(), QStringLiteral("deep_top.u_y.u_c"));
    QTRY_COMPARE(schematic.net_value("clk"), QStringLiteral("1"));
    grab("-leaf");
    sim.step_edges(1);
    QTRY_COMPARE(schematic.net_value("clk"), QStringLiteral("0"));
    schematic.open_node("nothing");
    QCOMPARE(schematic.instance_path(), QStringLiteral("deep_top.u_y.u_c"));
    const auto crumbs = schematic.findChildren<QToolButton*>("breadcrumb");
    QToolButton* top = nullptr;
    for (QToolButton* b : crumbs)
      if (b->text() == "deep_top" && b->isVisible()) top = b;
    QVERIFY(top);
    top->click();
    QTRY_COMPARE(schematic.instance_path(), QStringLiteral("deep_top"));
    schematic.show_instance("deep_top.u_x.u_c");
    QCOMPARE(schematic.instance_path(), QStringLiteral("deep_top.u_x.u_c"));
    schematic.show_instance("deep_top");

    // --- Logic as one block. ---
    const int detailed = schematic.node_names().size();
    schematic.set_show_logic(false);
    QVERIFY(schematic.node_names().size() < detailed);
    QVERIFY(schematic.node_item("logic"));
    QTRY_COMPARE(schematic.net_value("u_x", "low"), QStringLiteral("0x5"));
    grab("-collapsed");
    schematic.set_show_logic(true);

    // --- The GUI stays responsive while values change. ---
    {
      Heartbeat heartbeat;
      sim.run();
      QTRY_VERIFY_WITH_TIMEOUT(sim.state().cycles > 300000, 60000);
      QVERIFY2(heartbeat.longest() < kLongestPause,
               qPrintable(QString::number(heartbeat.longest())));
      sim.pause();
      QTRY_VERIFY(sim.state().state == RunState::Paused);
    }

    // --- A block dragged with the mouse stays there, also after rebuilding. ---
    QVERIFY(!QFile::exists(layoutFile));
    schematic.fit();
    QGraphicsItem* block = schematic.node_item("u_x");
    const QPointF before = block->pos();
    QGraphicsView* view = schematic.view();
    const QPoint grabbed = view->mapFromScene(block->sceneBoundingRect().center());
    QTest::mousePress(view->viewport(), Qt::LeftButton, {}, grabbed);
    for (int step = 1; step <= 4; ++step) {
      const QPoint at = grabbed + QPoint(15 * step, 20 * step);
      QMouseEvent move(QEvent::MouseMove, at, view->viewport()->mapToGlobal(at), Qt::NoButton,
                       Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(view->viewport(), &move);
    }
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, grabbed + QPoint(60, 80));
    const QPointF after = block->pos();
    QVERIFY(after != before);
    QVERIFY(QFile::exists(layoutFile));
    finished.clear();
    window.build();
    QVERIFY(finished.wait(kBuildTimeout));
    QVERIFY(schematic.node_item("u_x"));
    QVERIFY((schematic.node_item("u_x")->pos() - after).manhattanLength() < 2);
    schematic.reset_positions();
    QVERIFY((schematic.node_item("u_x")->pos() - before).manhattanLength() < 2);

    QVERIFY(window.close_project());
    QCOMPARE(schematic.instance_path(), QString());
  }

  // Acceptance of phase 6: a counter on a 7-segment display with a reset
  // button, put together entirely through the interface, running in real time.
  void aBoardIsAssembledInTheGui() {
    if (!AHS_GUI_HDL_TESTS) QSKIP("needs the HDL toolchain");
    const QString dir = QStringLiteral(WORK_DIR "/board");
    write(dir + "/counter.sv", read(QStringLiteral(HDL_DIR "/counter.sv")));
    const QString project = dir + "/board.ahs.json";

    MainWindow window;
    window.resize(1400, 900);
    window.show();
    BoardPanel& board = window.board();
    SimulationController& sim = window.simulation();
    QVERIFY(window.new_project(project));
    window.add_files({dir + "/counter.sv"});
    window.set_top_module("counter");
    QCOMPARE(board.palette_list()->count(), 9);
    QSignalSpy finished(&window.builder(), &BuildController::finished);
    window.build();
    QVERIFY(finished.wait(kBuildTimeout));
    QVERIFY2(sim.loaded(), qPrintable(window.log().toPlainText()));
    auto* tabs = qobject_cast<QTabWidget*>(window.centralWidget());
    QVERIFY(tabs);
    tabs->setCurrentWidget(&board);
    QVERIFY(board.block("counter"));

    // --- Components: from the palette and by dropping. ---
    const QString clock = board.add_component("clock", QPointF(20, 30));
    const QString button = board.add_component("button", QPointF(20, 170));
    Q_EMIT board.palette_list()->itemDoubleClicked(board.palette_list()->findItems(
        "7-segment display", Qt::MatchExactly).value(0));
    QCOMPARE(board.component_ids().size(), 3);
    const QString display = board.component_ids().at(2);
    QCOMPARE(clock, QStringLiteral("clk0"));
    QCOMPARE(button, QStringLiteral("button0"));

    // --- Parameters through the property editors. ---
    Q_EMIT board.component_selected(display);
    auto* digits = qobject_cast<QSpinBox*>(window.properties().editor("digits"));
    QVERIFY(digits);
    digits->setValue(2);
    // A parameter as the project file has it, empty if not written there.
    auto parameter = [&](const char* name) {
      const ahs::ParamTexts texts = board.parameter_texts(display);
      const auto it = texts.find(name);
      return it == texts.end() ? std::string() : it->second;
    };
    QTRY_COMPARE(parameter("digits"), std::string("2"));
    auto* mode = qobject_cast<QComboBox*>(window.properties().editor("mode"));
    QVERIFY(mode);
    mode->setCurrentText("hex");
    QTRY_COMPARE(parameter("mode"), std::string("hex"));
    QVERIFY(board.set_parameter(clock, "freq_hz", "1000"));
    const int problems = window.problems().topLevelItemCount();
    QVERIFY(!board.set_parameter(clock, "freq_hz", "fast"));
    QCOMPARE(window.problems().topLevelItemCount(), problems + 1);

    // --- Wiring: one wire drawn with the mouse, the others through the API. ---
    QGraphicsView* view = board.view();
    auto at = [&](const QString& name, const QString& port) {
      const auto p = board.pin_position(name, port);
      return view->mapFromScene(p.value_or(QPointF(-1000, -1000)));
    };
    auto drag = [&](const QPoint& from, const QPoint& to) {
      QTest::mousePress(view->viewport(), Qt::LeftButton, {}, from);
      QMouseEvent move(QEvent::MouseMove, to, view->viewport()->mapToGlobal(to), Qt::NoButton,
                       Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(view->viewport(), &move);
      QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, to);
    };
    drag(at(clock, "out"), at("counter", "clk"));
    QTRY_COMPARE(board.wire_count(), 1);
    // Drawn backwards, from the input to the output.
    drag(at("counter", "rst"), at(button, "out"));
    QTRY_COMPARE(board.wire_count(), 2);
    QVERIFY(board.connect_ends("counter.q", display + ".value"));
    QCOMPARE(board.wire_count(), 3);
    for (const QString& a : board.component_ids())
      for (const QString& b : board.component_ids())
        if (a != b)
          QVERIFY(!board.block(a)->sceneBoundingRect().intersects(
              board.block(b)->sceneBoundingRect()));
    QVERIFY(!board.connect_ends("counter.q", display + ".value"));  // already driven
    QVERIFY(!board.connect_ends(clock + ".out", button + ".out"));   // two outputs
    QCOMPARE(board.wire_count(), 3);

    // --- A narrow signal into a wide input asks which bit. ---
    const QString leds = board.add_component("led_bar", QPointF(420, 260));
    QVERIFY(board.set_parameter(leds, "count", "4"));
    int asked = 0;
    board.ask_bit = [&](const QString&, int suggested, int) {
      ++asked;
      return std::optional<int>(suggested);
    };
    QVERIFY(board.connect_ends(clock + ".out", leds + ".in"));
    QVERIFY(board.connect_ends(button + ".out", leds + ".in"));
    QCOMPARE(asked, 2);
    QVERIFY(read(project).contains("led0.in[1]"));
    QVERIFY(board.remove_component(leds));
    QCOMPARE(board.wire_count(), 3);

    // --- Run in real time; the button resets the counter. ---
    QVERIFY2(sim.loaded(), qPrintable(window.log().toPlainText()));
    QComboBox* speed = nullptr;
    for (QComboBox* box : window.findChildren<QComboBox*>())
      if (box->findText("real time") >= 0) speed = box;
    QVERIFY(speed);
    speed->setCurrentText("real time");
    sim.run();
    QElapsedTimer wall;
    wall.start();
    QTRY_VERIFY(sim.state().cycles >= 300);
    // 300 cycles of 1 kHz take 0.3 s: not much faster, nor much slower.
    QVERIFY2(wall.elapsed() > 200 && wall.elapsed() < 3000,
             qPrintable(QString::number(wall.elapsed())));
    QTRY_VERIFY(board.state_of(display).size() == 16);
    const QByteArray shot = qgetenv("AHS_GUI_SCREENSHOT");
    if (!shot.isEmpty()) {
      QTest::qWait(150);
      QString name = QString::fromLocal8Bit(shot);
      name.replace(".png", "-board.png");
      QVERIFY(window.grab().save(name));
    }

    // Hold the button with the mouse: the display shows 00 while it is held.
    const auto cap = board.block(button)->mapToScene(
        board.block(button)->boundingRect().center() + QPointF(-0.0, 8));
    QPoint press = view->mapFromScene(cap);
    QTest::mousePress(view->viewport(), Qt::LeftButton, {}, press);
    QTRY_COMPARE(window.signal_values().value_of(button + ".out"), QStringLiteral("1"));
    QTRY_COMPARE(window.signal_values().value_of("counter.q"), QStringLiteral("0x00"));
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, press);
    QTRY_COMPARE(window.signal_values().value_of(button + ".out"), QStringLiteral("0"));
    QTRY_VERIFY(window.signal_values().value_of("counter.q") != "0x00");

    // --- Editing while running restarts the simulation, still running. ---
    QVERIFY(board.set_parameter(clock, "freq_hz", "2000"));
    QTRY_VERIFY(sim.state().state == RunState::Running);
    sim.pause();
    QTRY_VERIFY(sim.state().state == RunState::Paused);

    // --- Deleting a wire with the keyboard; positions are kept. ---
    for (QGraphicsItem* item : view->scene()->items())
      item->setSelected(item->toolTip().startsWith(button + ".out"));
    QTest::keyClick(view, Qt::Key_Delete);
    QCOMPARE(board.wire_count(), 2);
    QVERIFY(board.connect_ends(button + ".out", "counter.rst"));
    QGraphicsItem* block = board.block(display);
    const QPoint grab = view->mapFromScene(block->mapToScene(QPointF(8, 8)));
    drag(grab, grab + QPoint(0, 90));
    QTRY_VERIFY(read(project).contains(("\"" + display + "\": [").toUtf8()));

    if (!shot.isEmpty()) {
      const QString bar = add_leds_and_switch(board);
      QVERIFY(!bar.isEmpty());
      sim.run();
      QTRY_VERIFY(sim.state().cycles > 300);
      QTest::qWait(200);
      QString name = QString::fromLocal8Bit(shot);
      name.replace(".png", "-all.png");
      QVERIFY(window.grab().save(name));
      QVERIFY(board.remove_component(bar));
      QVERIFY(board.remove_component("sw0"));
      sim.pause();
    }

    // --- All of it is in the project file. ---
    QVERIFY(window.close_project());
    MainWindow again;
    QVERIFY(again.open_project(project));
    QCOMPARE(again.board().component_ids(), QStringList({clock, button, display}));
    QCOMPARE(again.board().wire_count(), 3);
    QVERIFY(again.board().block("counter"));  // ports of the last build
  }

  // Phase 7 in the application: memory views, a VGA monitor and a serial
  // terminal, on copies of the examples.
  void memoryVideoAndSerialAreShown() {
    if (!AHS_GUI_HDL_TESTS) QSKIP("needs the HDL toolchain");
    auto copy = [](const QString& name, const QStringList& files) {
      const QString dir = QStringLiteral(WORK_DIR "/") + name;
      for (const QString& f : files)
        write(dir + "/" + f, read(QStringLiteral(EXAMPLES_DIR "/") + name + "/" + f));
      return dir + "/" + name + ".ahs.json";
    };
    const QByteArray shot = qgetenv("AHS_GUI_SCREENSHOT");
    auto grab = [&](QWidget& window, const char* what) {
      if (shot.isEmpty()) return;
      QTest::qWait(200);
      QString name = QString::fromLocal8Bit(shot);
      name.replace(".png", QStringLiteral("-%1.png").arg(what));
      QVERIFY(window.grab().save(name));
    };

    MainWindow window;
    window.resize(1500, 950);
    window.show();
    SimulationController& sim = window.simulation();
    MemoryPanel& memory = window.memory();
    auto* tabs = qobject_cast<QTabWidget*>(window.centralWidget());
    QVERIFY(tabs);
    QSignalSpy finished(&window.builder(), &BuildController::finished);
    auto build = [&] {
      finished.clear();
      window.build();
      QVERIFY(finished.wait(kBuildTimeout));
      QVERIFY2(sim.loaded(), qPrintable(window.log().toPlainText()));
    };

    // --- A framebuffer: the saved views of the project. ---
    const QString framebuffer = copy("framebuffer", {"framebuffer.sv", "framebuffer.ahs.json"});
    QVERIFY(window.open_project(framebuffer));
    build();
    tabs->setCurrentWidget(&memory);
    QCOMPARE(memory.saved_box()->count(), 2);
    QCOMPARE(memory.saved_box()->currentText(), QStringLiteral("screen"));
    QCOMPARE(memory.memory_box()->currentText(), QStringLiteral("framebuffer.vram"));
    sim.step_time(20 * ahs::kMicrosecond);
    auto pixel = [&](int x, int y) {
      return memory.image().isNull() ? QRgb(0) : memory.image().pixel(x, y);
    };
    QTRY_COMPARE(pixel(0, 0), qRgb(0, 0, 255));  // the diagonal starts blue
    QCOMPARE(pixel(63, 47), qRgb(0, 0, 0));      // not drawn yet
    sim.step_time(4 * ahs::kMillisecond);
    QTRY_COMPARE(pixel(63, 0), qRgb(255, 0, 0));
    QCOMPARE(memory.image().size(), QSize(64, 48));
    grab(window, "picture");

    // The same memory as numbers, with what changed highlighted.
    const auto words = ahs::parse_memory_view(
        R"({"id":"w","source":{"path":"framebuffer.vram"},"view":{"type":"hex"}})");
    sim.reset();
    memory.set_view(words);
    auto cell = [&](int column) {
      return memory.model().data(memory.model().index(0, column), Qt::DisplayRole).toString();
    };
    QTRY_COMPARE(cell(1), QStringLiteral("00"));
    QCOMPARE(memory.model().rowCount(), 192);
    // One pixel per microsecond after the reset: word 8, the first red one, is
    // written by 14 us.
    sim.step_time(14 * ahs::kMicrosecond);
    QTRY_COMPARE(cell(8), QStringLiteral("20"));
    QVERIFY(memory.model().changed(8));
    QVERIFY(!memory.model().changed(100));
    grab(window, "hex");

    // As a text screen: every word a character, the glyphs from a file. Here
    // glyph 0x20 is a solid block and all others are empty.
    QByteArray glyphs = "@40 ff ff";
    write(QFileInfo(framebuffer).path() + "/font.hex", glyphs);
    memory.set_view(ahs::parse_memory_view(
        R"({"id":"t","source":{"path":"framebuffer.vram"},"view":{"type":"text_mode",
            "width":16,"height":2,"font":"font.hex","glyph_height":2}})"));
    QTRY_COMPARE(memory.image().size(), QSize(128, 4));
    QCOMPARE(memory.image().pixel(8 * 8, 0), qRgb(0xaa, 0xaa, 0xaa));  // word 8 is 0x20
    QCOMPARE(memory.image().pixel(0, 0), qRgb(0, 0, 0));
    memory.set_view(words);

    // --- Saving and deleting a view writes the project file. ---
    memory.save_as("raw");
    QTRY_COMPARE(memory.saved_box()->count(), 3);
    QVERIFY(read(framebuffer).contains("\"raw\""));
    for (QPushButton* b : memory.findChildren<QPushButton*>())
      if (b->text() == "Delete View") b->click();
    QTRY_COMPARE(memory.saved_box()->count(), 2);
    QVERIFY(!read(framebuffer).contains("\"raw\""));

    // --- A VGA monitor on the board. ---
    QVERIFY(window.open_project(copy("vga_pattern", {"vga_pattern.sv", "vga_pattern.ahs.json"})));
    build();
    tabs->setCurrentWidget(&window.board());
    sim.step_time(40 * ahs::kMillisecond);
    QTRY_VERIFY_WITH_TIMEOUT(sim.state().time >= 40 * ahs::kMillisecond, 60000);
    QTRY_VERIFY(!window.board().state_of("vga0").empty() && window.board().state_of("vga0")[0] >= 1);
    grab(window, "vga");

    // --- A serial terminal, in both directions. ---
    QVERIFY(window.open_project(copy("uart_echo", {"uart_echo.sv", "uart_echo.ahs.json"})));
    build();
    TerminalPanel& terminal = window.terminal();
    QCOMPARE(terminal.component_box()->currentText(), QStringLiteral("uart0"));
    sim.step_time(3 * ahs::kMillisecond);
    QTRY_COMPARE(terminal.text_of("uart0"), QStringLiteral("Hello from HDL!\n"));
    terminal.input()->setText("ping");
    QTest::keyClick(terminal.input(), Qt::Key_Return);
    sim.step_time(2 * ahs::kMillisecond);
    QTRY_COMPARE(terminal.text_of("uart0"), QStringLiteral("Hello from HDL!\nping\n"));
    QVERIFY(!window.log().toPlainText().contains("ping"));
    for (QWidget* w = terminal.parentWidget(); w; w = w->parentWidget())
      if (auto* dock = qobject_cast<QDockWidget*>(w)) dock->raise();
    grab(window, "uart");
  }

  void buildRunStepAndFixAnError() {
    if (!AHS_GUI_HDL_TESTS) QSKIP("needs the HDL toolchain");
    const QString dir = QStringLiteral(WORK_DIR "/blinky");
    const QString project = dir + "/blinky.ahs.json";
    const QString source = dir + "/blinky.sv";
    write(project, kBlinkyProject);
    write(source, read(QStringLiteral(HDL_DIR "/blinky.sv")));

    MainWindow window;
    window.show();
    QVERIFY(window.open_project(project));
    SimulationController& sim = window.simulation();
    QSignalSpy finished(&window.builder(), &BuildController::finished);

    // --- Build, with the event loop alive. ---
    {
      Heartbeat heartbeat;
      window.build();
      QVERIFY(window.builder().running());
      QVERIFY(finished.wait(kBuildTimeout));
      QVERIFY(heartbeat.beats() > 10);
      QVERIFY2(heartbeat.longest() < kLongestPause,
               qPrintable(QString::number(heartbeat.longest())));
    }
    QVERIFY2(sim.loaded(), qPrintable(window.log().toPlainText()));
    QCOMPARE(window.signal_values().value_of("blinky.led"), QStringLiteral("0"));
    QCOMPARE(window.project_panel().findItems("blinky : blinky", Qt::MatchRecursive).size(), 1);

    // --- Step: the LED is bit 3 of a counter released from reset at 50 ns. ---
    sim.step_cycles(9);
    QTRY_COMPARE(sim.state().cycles, 9u);
    QTRY_VERIFY(sim.state().state == RunState::Paused);
    QCOMPARE(window.signal_values().value_of("blinky.led"), QStringLiteral("0"));
    sim.step_cycles(1);
    QTRY_COMPARE(window.signal_values().value_of("blinky.led"), QStringLiteral("1"));

    // --- The Step button advances one clock edge by default, so both levels show. ---
    auto* unit = window.findChild<QComboBox*>("stepUnit");
    QVERIFY(unit);
    QCOMPARE(unit->currentText(), QStringLiteral("clock edges"));
    QAction* step = nullptr;
    for (QAction* a : window.findChildren<QAction*>())
      if (a->text() == QStringLiteral("&Step")) step = a;
    QVERIFY(step);
    for (const char* level : {"0", "1", "0", "1"}) {
      QTRY_VERIFY(step->isEnabled());
      const std::uint64_t before = sim.state().edges;
      step->trigger();
      QTRY_COMPARE(sim.state().edges, before + 1);
      QCOMPARE(window.signal_values().value_of("blinky.clk"), QString::fromLatin1(level));
    }

    // --- Run flat out, with the event loop alive. ---
    {
      Heartbeat heartbeat;
      sim.run();
      // Generous: instrumented builds simulate several times slower.
      QTRY_VERIFY_WITH_TIMEOUT(sim.state().cycles > 1000000, 60000);
      QTRY_VERIFY(sim.state().cycles_per_second > 0);
      QVERIFY2(heartbeat.longest() < kLongestPause,
               qPrintable(QString::number(heartbeat.longest())));
    }
    const QByteArray shot = qgetenv("AHS_GUI_SCREENSHOT");
    if (!shot.isEmpty()) {
      QTest::qWait(100);
      QVERIFY(window.grab().save(QString::fromLocal8Bit(shot)));
    }
    sim.pause();
    QTRY_VERIFY(sim.state().state == RunState::Paused);
    const ahs::Time stopped = sim.state().time;
    QTest::qWait(100);
    QCOMPARE(sim.state().time, stopped);
    sim.reset();
    QTRY_COMPARE(sim.state().time, ahs::Time(0));

    // --- A syntax error typed into the editor: saved by the build, located. ---
    CodeEditor* editor = window.editors().open_file(source);
    QVERIFY(editor);
    QString text = editor->toPlainText();
    const int at = text.indexOf("count <= '0;");
    QVERIFY(at > 0);
    const int line = text.left(at).count('\n') + 1;
    text.remove(at + 11, 1);
    editor->selectAll();
    editor->insertPlainText(text);
    finished.clear();
    window.build();
    QVERIFY(!sim.loaded());
    QVERIFY(finished.wait(kBuildTimeout));
    QVERIFY(!sim.loaded());
    QVERIFY(read(source).contains("count <= '0\n"));
    QVERIFY(window.problems().topLevelItemCount() >= 1);
    QTreeWidgetItem* problem = window.problems().topLevelItem(0);
    QCOMPARE(problem->text(2), QStringLiteral("blinky.sv:%1").arg(line));
    editor->go_to(1);
    Q_EMIT window.problems().itemActivated(problem, 0);
    QCOMPARE(window.editors().current(), editor);
    QCOMPARE(editor->textCursor().blockNumber() + 1, line);
    if (!shot.isEmpty()) {
      QTest::qWait(100);
      QString name = QString::fromLocal8Bit(shot);
      name.replace(".png", "-error.png");
      QVERIFY(window.grab().save(name));
    }

    // --- Fixed again, and cancelling a build. ---
    editor->selectAll();
    editor->insertPlainText(text.insert(at + 11, ';'));
    finished.clear();
    window.build();
    QVERIFY(finished.wait(kBuildTimeout));
    QVERIFY(sim.loaded());
    QCOMPARE(window.problems().topLevelItemCount(), 0);

    QVERIFY(QDir(dir + "/.cache").removeRecursively());
    finished.clear();
    window.build();
    window.builder().cancel();
    QVERIFY(finished.wait(kBuildTimeout));
    QVERIFY(!sim.loaded());
    QVERIFY(window.log().toPlainText().contains("cancelled"));

    // --- Closing while a build and nothing else runs must not hang. ---
    window.build();
    QVERIFY(window.close());
  }
};

QTEST_MAIN(GuiTest)
#include "test_gui.moc"
