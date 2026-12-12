#include "ui/theme.hpp"

#include <QDir>
#include <QFile>
#include <QFont>
#include <QPalette>
#include <QStyleFactory>

namespace aaplot {

namespace {

QString write_ui_icon_svg(const QString& filename, const char* svg_bytes) {
    QString path = QDir::tempPath() + "/" + filename;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(svg_bytes);
        f.close();
    }
    return path.replace('\\', '/');
}

} // namespace

void apply_app_theme(QApplication& app, ThemeMode mode) {
    app.setStyle(QStyleFactory::create("Fusion"));
    QFont base_font("Segoe UI", 9);
    app.setFont(base_font);

    const QString arrow_light = write_ui_icon_svg(
        "aafpa_arrow_light.svg",
        "<svg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 12 12'>"
        "<path d='M2.5 4.25 L6 7.75 L9.5 4.25' fill='none' stroke='#475569' stroke-width='1.7' stroke-linecap='round' stroke-linejoin='round'/>"
        "</svg>");
    const QString arrow_dark = write_ui_icon_svg(
        "aafpa_arrow_dark.svg",
        "<svg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 12 12'>"
        "<path d='M2.5 4.25 L6 7.75 L9.5 4.25' fill='none' stroke='#CBD5E1' stroke-width='1.7' stroke-linecap='round' stroke-linejoin='round'/>"
        "</svg>");
    const QString check_light = write_ui_icon_svg(
        "aafpa_check_light.svg",
        "<svg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 12 12'>"
        "<path d='M2.2 6.2 L4.8 8.8 L9.8 3.2' fill='none' stroke='#FFFFFF' stroke-width='2.0' stroke-linecap='round' stroke-linejoin='round'/>"
        "</svg>");
    const QString check_dark = write_ui_icon_svg(
        "aafpa_check_dark.svg",
        "<svg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 12 12'>"
        "<path d='M2.2 6.2 L4.8 8.8 L9.8 3.2' fill='none' stroke='#020617' stroke-width='2.0' stroke-linecap='round' stroke-linejoin='round'/>"
        "</svg>");

    if (mode == ThemeMode::Light) {
        QPalette pal;
        pal.setColor(QPalette::Window, QColor(241, 245, 249));
        pal.setColor(QPalette::WindowText, QColor(15, 23, 42));
        pal.setColor(QPalette::Base, QColor(255, 255, 255));
        pal.setColor(QPalette::AlternateBase, QColor(248, 250, 252));
        pal.setColor(QPalette::ToolTipBase, QColor(15, 23, 42));
        pal.setColor(QPalette::ToolTipText, QColor(248, 250, 252));
        pal.setColor(QPalette::Text, QColor(15, 23, 42));
        pal.setColor(QPalette::Button, QColor(255, 255, 255));
        pal.setColor(QPalette::ButtonText, QColor(30, 41, 59));
        pal.setColor(QPalette::Highlight, QColor(13, 148, 136));
        pal.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
        pal.setColor(QPalette::PlaceholderText, QColor(148, 163, 184));
        app.setPalette(pal);

        app.setStyleSheet(QString(R"(
            QMainWindow, QDialog { background-color: #F1F5F9; color: #0F172A; }
            QWidget { color: #0F172A; font-family: "Segoe UI", "Microsoft YaHei UI", sans-serif; }
            QScrollArea, QScrollArea > QWidget > QWidget { background-color: transparent; border: none; }
            QSplitter::handle { background-color: #CBD5E1; width: 2px; height: 2px; }
            QFrame#NavSidebar { background-color: #0F172A; border-right: 1px solid #1E293B; }
            QLabel#BrandTitle { color: #F8FAFC; font-size: 14px; font-weight: 700; }
            QLabel#BrandSubtitle { color: #94A3B8; font-size: 10px; }
            QPushButton[nav="true"] {
                background-color: transparent; color: #CBD5E1; border: none; border-radius: 8px;
                padding: 9px 12px; text-align: left; font-size: 12px; font-weight: 500;
            }
            QPushButton[nav="true"]:hover { background-color: #1E293B; color: #F8FAFC; }
            QPushButton[nav="true"][active="true"] { background-color: #0D9488; color: #FFFFFF; font-weight: 700; }
            QGroupBox {
                background-color: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 9px;
                margin-top: 13px; padding: 12px 10px 10px 10px; font-weight: 600; color: #0F172A;
            }
            QGroupBox::title {
                subcontrol-origin: margin; subcontrol-position: top left; left: 10px; padding: 0 5px;
                background-color: #FFFFFF; color: #0F766E; font-size: 11px; font-weight: 700;
            }
            QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit, QTextEdit {
                background-color: #F8FAFC; border: 1px solid #CBD5E1; border-radius: 6px; padding: 3px 7px;
                min-height: 22px; color: #0F172A; selection-background-color: #0D9488; selection-color: #FFFFFF;
            }
            QSpinBox, QDoubleSpinBox { padding: 2px 6px; }
            QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
                subcontrol-origin: border; subcontrol-position: right; width: 0px; border: none;
            }
            QSpinBox::up-arrow, QSpinBox::down-arrow, QDoubleSpinBox::up-arrow, QDoubleSpinBox::down-arrow {
                image: none; width: 0px; height: 0px;
            }
            QSpinBox QLineEdit, QDoubleSpinBox QLineEdit, QAbstractSpinBox QLineEdit {
                background-color: transparent; border: none; border-radius: 0px;
                padding: 0px; margin: 0px; min-height: 0px; color: #0F172A;
            }
            QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus {
                border: 1.5px solid #0D9488; background-color: #FFFFFF;
            }
            QSpinBox QLineEdit:focus, QDoubleSpinBox QLineEdit:focus, QAbstractSpinBox QLineEdit:focus {
                border: none; background-color: transparent; padding: 0px; margin: 0px; color: #0F172A;
            }
            QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled {
                background-color: #E2E8F0; color: #94A3B8;
            }
            QSpinBox QLineEdit:disabled, QDoubleSpinBox QLineEdit:disabled, QAbstractSpinBox QLineEdit:disabled {
                background-color: transparent; border: none; padding: 0px; margin: 0px; color: #94A3B8;
            }
            QComboBox { padding: 3px 4px 3px 7px; }
            QComboBox::drop-down {
                subcontrol-origin: border; subcontrol-position: top right;
                background-color: #F1F5F9; border-left: 1px solid #CBD5E1;
                border-top-right-radius: 5px; border-bottom-right-radius: 5px; width: 20px;
            }
            QComboBox::down-arrow { image: url(%1); width: 11px; height: 11px; }
            QComboBox QAbstractItemView {
                background-color: #FFFFFF; color: #0F172A; border: 1px solid #CBD5E1;
                selection-background-color: #0D9488; selection-color: #FFFFFF;
            }
            QCheckBox { spacing: 6px; color: #0F172A; }
            QCheckBox::indicator {
                width: 15px; height: 15px; border-radius: 4px;
                border: 1px solid #94A3B8; background-color: #FFFFFF;
            }
            QCheckBox::indicator:checked { background-color: #0D9488; border-color: #0D9488; image: url(%2); }
            QPushButton {
                background-color: #FFFFFF; color: #1E293B; border: 1px solid #CBD5E1;
                border-radius: 7px; padding: 5px 11px; font-weight: 600;
            }
            QPushButton:hover { background-color: #F1F5F9; border-color: #94A3B8; }
            QPushButton:disabled { background-color: #E2E8F0; color: #94A3B8; border-color: #CBD5E1; }
            QPushButton[primary="true"] { background-color: #0D9488; color: #FFFFFF; border: 1px solid #0F766E; }
            QPushButton[primary="true"]:hover { background-color: #0F766E; }
            QPushButton[primary="true"]:disabled { background-color: #99F6E4; color: #FFFFFF; border-color: #99F6E4; }
            QPushButton[danger="true"] { background-color: #EF4444; color: #FFFFFF; border: 1px solid #DC2626; }
            QPushButton[danger="true"]:hover { background-color: #DC2626; }
            QTabWidget::pane { border: 1px solid #E2E8F0; border-radius: 8px; background-color: #F8FAFC; top: -1px; }
            QTabBar::tab {
                background-color: #E2E8F0; color: #475569; border-top-left-radius: 6px; border-top-right-radius: 6px;
                padding: 6px 10px; margin-right: 2px; font-weight: 600;
            }
            QTabBar::tab:selected { background-color: #FFFFFF; color: #0F766E; border-bottom: 2px solid #0D9488; }
            QListWidget, QTableWidget, QTreeView {
                background-color: #FFFFFF; color: #0F172A; border: 1px solid #CBD5E1; border-radius: 6px;
                alternate-background-color: #F8FAFC;
            }
            QHeaderView { background-color: #F1F5F9; border: none; }
            QHeaderView::section, QTableCornerButton::section {
                background-color: #F1F5F9; color: #334155; border: none; border-bottom: 1px solid #CBD5E1;
                padding: 5px 6px; font-weight: 600;
            }
            QMenu { background-color: #FFFFFF; color: #0F172A; border: 1px solid #CBD5E1; padding: 4px; }
            QMenu::item { padding: 6px 18px; border-radius: 4px; }
            QMenu::item:selected { background-color: #0D9488; color: #FFFFFF; }
            QProgressBar { border: none; border-radius: 4px; background-color: #E2E8F0; height: 8px; }
            QProgressBar::chunk { background-color: #0D9488; border-radius: 4px; }
            QStatusBar { background-color: #FFFFFF; border-top: 1px solid #E2E8F0; color: #334155; }
            QLabel[pageHeader="true"] { font-size: 16px; font-weight: 700; color: #0F172A; }
            QLabel[pageDesc="true"] { font-size: 11px; color: #64748B; }
            QLabel[badge="true"] {
                background-color: #CCFBF1; color: #0F766E; border-radius: 10px; padding: 2px 9px;
                font-size: 10px; font-weight: 700;
            }
        )").arg(arrow_light, check_light));
    } else {
        // Complete dark QPalette so NO native Qt6 widget/viewport/popup/header ever flashes bright white!
        QPalette pal;
        pal.setColor(QPalette::Window, QColor(11, 17, 32));
        pal.setColor(QPalette::WindowText, QColor(226, 232, 240));
        pal.setColor(QPalette::Base, QColor(15, 23, 42));
        pal.setColor(QPalette::AlternateBase, QColor(22, 32, 50));
        pal.setColor(QPalette::ToolTipBase, QColor(30, 41, 59));
        pal.setColor(QPalette::ToolTipText, QColor(241, 245, 249));
        pal.setColor(QPalette::Text, QColor(226, 232, 240));
        pal.setColor(QPalette::Button, QColor(30, 41, 59));
        pal.setColor(QPalette::ButtonText, QColor(226, 232, 240));
        pal.setColor(QPalette::BrightText, QColor(248, 250, 252));
        pal.setColor(QPalette::Link, QColor(45, 212, 191));
        pal.setColor(QPalette::Highlight, QColor(20, 184, 166));
        pal.setColor(QPalette::HighlightedText, QColor(2, 6, 23));
        pal.setColor(QPalette::PlaceholderText, QColor(100, 116, 139));
        pal.setColor(QPalette::Disabled, QPalette::Text, QColor(100, 116, 139));
        pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(100, 116, 139));
        pal.setColor(QPalette::Disabled, QPalette::WindowText, QColor(100, 116, 139));
        app.setPalette(pal);

        app.setStyleSheet(QString(R"(
            QMainWindow, QDialog { background-color: #0B1120; color: #E2E8F0; }
            QWidget { color: #E2E8F0; font-family: "Segoe UI", "Microsoft YaHei UI", sans-serif; }
            QScrollArea, QScrollArea > QWidget > QWidget, QAbstractScrollArea::viewport {
                background-color: #0B1120; border: none;
            }
            QSplitter::handle { background-color: #1E293B; width: 2px; height: 2px; }
            QFrame#NavSidebar { background-color: #020617; border-right: 1px solid #1E293B; }
            QLabel#BrandTitle { color: #F8FAFC; font-size: 14px; font-weight: 700; }
            QLabel#BrandSubtitle { color: #64748B; font-size: 10px; }
            QPushButton[nav="true"] {
                background-color: transparent; color: #94A3B8; border: none; border-radius: 8px;
                padding: 9px 12px; text-align: left; font-size: 12px; font-weight: 500;
            }
            QPushButton[nav="true"]:hover { background-color: #1E293B; color: #F8FAFC; }
            QPushButton[nav="true"][active="true"] { background-color: #14B8A6; color: #020617; font-weight: 700; }
            QGroupBox {
                background-color: #111827; border: 1px solid #1E293B; border-radius: 9px;
                margin-top: 13px; padding: 12px 10px 10px 10px; font-weight: 600; color: #E2E8F0;
            }
            QGroupBox::title {
                subcontrol-origin: margin; subcontrol-position: top left; left: 10px; padding: 0 5px;
                background-color: #111827; color: #2DD4BF; font-size: 11px; font-weight: 700;
            }
            QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit, QTextEdit {
                background-color: #0F172A; border: 1px solid #334155; border-radius: 6px; padding: 3px 7px;
                min-height: 22px; color: #F1F5F9; selection-background-color: #14B8A6; selection-color: #020617;
            }
            QSpinBox, QDoubleSpinBox { padding: 2px 6px; }
            QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
                subcontrol-origin: border; subcontrol-position: right; width: 0px; border: none;
            }
            QSpinBox::up-arrow, QSpinBox::down-arrow, QDoubleSpinBox::up-arrow, QDoubleSpinBox::down-arrow {
                image: none; width: 0px; height: 0px;
            }
            QSpinBox QLineEdit, QDoubleSpinBox QLineEdit, QAbstractSpinBox QLineEdit {
                background-color: transparent; border: none; border-radius: 0px;
                padding: 0px; margin: 0px; min-height: 0px; color: #F1F5F9;
            }
            QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus {
                border: 1.5px solid #14B8A6; background-color: #0B1120;
            }
            QSpinBox QLineEdit:focus, QDoubleSpinBox QLineEdit:focus, QAbstractSpinBox QLineEdit:focus {
                border: none; background-color: transparent; padding: 0px; margin: 0px; color: #F1F5F9;
            }
            QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled {
                background-color: #1E293B; color: #64748B; border-color: #1E293B;
            }
            QSpinBox QLineEdit:disabled, QDoubleSpinBox QLineEdit:disabled, QAbstractSpinBox QLineEdit:disabled {
                background-color: transparent; border: none; padding: 0px; margin: 0px; color: #64748B;
            }
            QComboBox { padding: 3px 4px 3px 7px; }
            QComboBox::drop-down {
                subcontrol-origin: border; subcontrol-position: top right;
                background-color: #1E293B; border-left: 1px solid #334155;
                border-top-right-radius: 5px; border-bottom-right-radius: 5px; width: 20px;
            }
            QComboBox::down-arrow { image: url(%1); width: 11px; height: 11px; }
            QComboBox QAbstractItemView {
                background-color: #0F172A; color: #F1F5F9; border: 1px solid #334155;
                selection-background-color: #14B8A6; selection-color: #020617;
            }
            QCheckBox { spacing: 6px; color: #E2E8F0; }
            QCheckBox::indicator {
                width: 15px; height: 15px; border-radius: 4px;
                border: 1px solid #475569; background-color: #0F172A;
            }
            QCheckBox::indicator:checked { background-color: #14B8A6; border-color: #14B8A6; image: url(%2); }
            QPushButton {
                background-color: #1E293B; color: #E2E8F0; border: 1px solid #334155;
                border-radius: 7px; padding: 5px 11px; font-weight: 600;
            }
            QPushButton:hover { background-color: #334155; border-color: #475569; }
            QPushButton:disabled { background-color: #111827; color: #475569; border-color: #1E293B; }
            QPushButton[primary="true"] { background-color: #14B8A6; color: #020617; border: 1px solid #0D9488; }
            QPushButton[primary="true"]:hover { background-color: #2DD4BF; }
            QPushButton[primary="true"]:disabled { background-color: #134E4A; color: #64748B; border-color: #134E4A; }
            QPushButton[danger="true"] { background-color: #DC2626; color: #FFFFFF; border: 1px solid #B91C1C; }
            QPushButton[danger="true"]:hover { background-color: #EF4444; }
            QTabWidget::pane { border: 1px solid #1E293B; border-radius: 8px; background-color: #0B1120; top: -1px; }
            QTabBar::tab {
                background-color: #1E293B; color: #94A3B8; border-top-left-radius: 6px; border-top-right-radius: 6px;
                padding: 6px 10px; margin-right: 2px; font-weight: 600;
            }
            QTabBar::tab:selected { background-color: #111827; color: #2DD4BF; border-bottom: 2px solid #14B8A6; }
            QListWidget, QTableWidget, QTreeView {
                background-color: #0F172A; color: #E2E8F0; border: 1px solid #1E293B; border-radius: 6px;
                alternate-background-color: #162032; gridline-color: #1E293B;
            }
            QListWidget::item:selected, QTableWidget::item:selected, QTreeView::item:selected {
                background-color: #0F766E; color: #F8FAFC;
            }
            QHeaderView { background-color: #1E293B; border: none; }
            QHeaderView::section, QTableCornerButton::section {
                background-color: #1E293B; color: #CBD5E1; border: none; border-bottom: 1px solid #334155;
                padding: 5px 6px; font-weight: 600;
            }
            QMenu { background-color: #0F172A; color: #E2E8F0; border: 1px solid #334155; padding: 4px; }
            QMenu::item { padding: 6px 18px; border-radius: 4px; }
            QMenu::item:selected { background-color: #14B8A6; color: #020617; }
            QScrollBar:vertical, QScrollBar:horizontal {
                background-color: #0B1120; width: 10px; height: 10px; border: none;
            }
            QScrollBar::handle:vertical, QScrollBar::handle:horizontal {
                background-color: #334155; border-radius: 5px; min-height: 24px; min-width: 24px;
            }
            QScrollBar::handle:hover { background-color: #475569; }
            QScrollBar::add-line, QScrollBar::sub-line { background: none; border: none; height: 0; width: 0; }
            QProgressBar { border: none; border-radius: 4px; background-color: #1E293B; height: 8px; }
            QProgressBar::chunk { background-color: #14B8A6; border-radius: 4px; }
            QStatusBar { background-color: #020617; border-top: 1px solid #1E293B; color: #94A3B8; }
            QLabel[pageHeader="true"] { font-size: 16px; font-weight: 700; color: #F8FAFC; }
            QLabel[pageDesc="true"] { font-size: 11px; color: #94A3B8; }
            QLabel[badge="true"] {
                background-color: #134E4A; color: #5EEAD4; border-radius: 10px; padding: 2px 9px;
                font-size: 10px; font-weight: 700;
            }
        )").arg(arrow_dark, check_dark));
    }
}

} // namespace aaplot
