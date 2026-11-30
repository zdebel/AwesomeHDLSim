#include "app/build_controller.h"

#include <chrono>

#include "app/qt_util.h"

namespace ahs::gui {

void BuildController::start(const QString& project_file, const Toolchain& preset) {
  if (running_) return;
  running_ = true;
  // Assigning over a finished thread joins it.
  thread_ = std::jthread([this, project_file, project = to_path(project_file),
                          preset](std::stop_token stop) {
    const auto start = std::chrono::steady_clock::now();
    BuildOutcome outcome;
    outcome.project_file = project_file;
    try {
      const BuildSettings settings = load_build_settings(project);
      const Toolchain toolchain = Toolchain::detect(preset);
      BuildOptions options;
      options.stop = stop;
      options.progress = [this](const Progress& p) {
        QString text = qs(p.stage);
        if (p.total) text += QStringLiteral(" %1/%2").arg(p.done).arg(p.total);
        if (!p.text.empty()) text += " " + qs(p.text);
        QMetaObject::invokeMethod(
            this, [this, text] { Q_EMIT progress(text); }, Qt::QueuedConnection);
      };
      outcome.result = build(settings, toolchain, options);
    } catch (const std::exception& e) {
      outcome.error = QString::fromUtf8(e.what());
    }
    outcome.seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    QMetaObject::invokeMethod(
        this,
        [this, outcome] {
          running_ = false;
          Q_EMIT finished(outcome);
        },
        Qt::QueuedConnection);
  });
}

}  // namespace ahs::gui
