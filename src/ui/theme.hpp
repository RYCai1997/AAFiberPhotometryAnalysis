#pragma once

#include <QApplication>

namespace aaplot {

enum class ThemeMode {
    Light,
    Dark
};

void apply_app_theme(QApplication& app, ThemeMode mode);

} // namespace aaplot
