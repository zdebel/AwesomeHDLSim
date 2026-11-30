// Runs the compiler in a worker thread.
#pragma once
#include <QObject>
#include <QString>
#include <thread>

#include "awesomehdlsim/compiler.h"

namespace ahs::gui {

struct BuildOutcome {
  QString project_file;
  BuildResult result;
  QString error;  // a problem with the setup, if the build could not run
  double seconds = 0;
};

class BuildController : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;

  bool running() const { return running_; }
  // Does nothing while a build is running.
  void start(const QString& project_file, const Toolchain& preset);
  void cancel() { thread_.request_stop(); }

 Q_SIGNALS:
  // Both are delivered in the thread of this object.
  void progress(const QString& text);
  void finished(const ahs::gui::BuildOutcome& outcome);

 private:
  bool running_ = false;
  std::jthread thread_;  // destroyed, and thereby cancelled and joined, first
};

}  // namespace ahs::gui
