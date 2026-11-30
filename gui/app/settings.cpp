#include "app/settings.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QSettings>
#include <array>

#include "app/qt_util.h"

namespace ahs::gui {

namespace {

struct Entry {
  const char* key;
  const char* label;
  const char* hint;
};

constexpr std::array<Entry, 3> kEntries{{
    {"toolchain/ossCadRoot", "OSS CAD Suite directory",
     "AHS_OSS_CAD_ROOT or ~/tools/oss-cad-suite"},
    {"toolchain/cxx", "C++ compiler", "CXX or c++"},
    {"toolchain/ninja", "Ninja", "AHS_NINJA or ninja"},
}};

}  // namespace

Toolchain toolchain_settings() {
  const QSettings settings;
  Toolchain t;
  t.oss_cad_root = to_path(settings.value(kEntries[0].key).toString());
  t.cxx = to_path(settings.value(kEntries[1].key).toString());
  t.ninja = to_path(settings.value(kEntries[2].key).toString());
  return t;
}

void show_settings_dialog(QWidget* parent) {
  QSettings settings;
  QDialog dialog(parent);
  dialog.setWindowTitle(QDialog::tr("Settings"));
  auto* form = new QFormLayout(&dialog);
  std::array<QLineEdit*, kEntries.size()> edits{};
  for (std::size_t i = 0; i < kEntries.size(); ++i) {
    edits[i] = new QLineEdit(settings.value(kEntries[i].key).toString());
    edits[i]->setPlaceholderText(QDialog::tr("default: %1").arg(kEntries[i].hint));
    edits[i]->setMinimumWidth(420);
    form->addRow(QDialog::tr(kEntries[i].label), edits[i]);
  }
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  form->addRow(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) return;
  for (std::size_t i = 0; i < kEntries.size(); ++i)
    settings.setValue(kEntries[i].key, edits[i]->text().trimmed());
}

}  // namespace ahs::gui
