// The serial terminals of the board: what the design sent, and a line to send
// to it.
#pragma once
#include <QComboBox>
#include <QLineEdit>
#include <QMap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QString>
#include <QWidget>

#include "app/simulation_controller.h"

namespace ahs::gui {

class TerminalPanel : public QWidget {
  Q_OBJECT
 public:
  explicit TerminalPanel(SimulationController& simulation, QWidget* parent = nullptr);

  void clear();
  // What a component has sent so far.
  QString text_of(const QString& id) const { return texts_.value(id); }
  QComboBox* component_box() const { return component_; }
  QLineEdit* input() const { return input_; }

 private:
  void list_components();
  void receive(const Message& message);
  void show_current();
  void send();

  SimulationController& simulation_;
  QComboBox *component_, *ending_;
  QPlainTextEdit* output_;
  QLineEdit* input_;
  QPushButton* send_;
  QMap<QString, QString> texts_;
};

}  // namespace ahs::gui
