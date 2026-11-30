// The application driven through its public interface, normally off screen.
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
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
