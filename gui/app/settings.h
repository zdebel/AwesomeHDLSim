// Application settings: where the toolchain is.
#pragma once
#include <QWidget>

#include "awesomehdlsim/compiler.h"

namespace ahs::gui {

// The settings that are filled in; empty fields are left to Toolchain::detect().
Toolchain toolchain_settings();

// Modal dialog editing them.
void show_settings_dialog(QWidget* parent);

}  // namespace ahs::gui
