#include <QApplication>

#include "app/main_window.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setOrganizationName(QStringLiteral("AwesomeHDLSim"));
  QApplication::setApplicationName(QStringLiteral("AwesomeHDLSim"));
  ahs::gui::MainWindow window;
  window.show();
  const QStringList arguments = QApplication::arguments();
  if (arguments.size() > 1) window.open_project(arguments.at(1));
  return QApplication::exec();
}
