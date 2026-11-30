// The application driven through its public interface, normally off screen.
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>
#include <QTextBlock>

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
