// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Appearance.hpp"

#include <QApplication>
#include <QSettings>
#include <QStyleHints>
#include <utility>

namespace ocam::gui {
namespace {

const QString kKey = QStringLiteral("colorScheme");

ThemeColors lightTheme() {
    ThemeColors t;
    t.dark = false;
    t.window = QColor(0xf3, 0xf4, 0xf6);
    t.surface = QColor(0xfa, 0xfa, 0xfb);
    t.field = QColor(0xff, 0xff, 0xff);
    t.alternate = QColor(0xf7, 0xf8, 0xfa);
    t.button = QColor(0xff, 0xff, 0xff);
    t.buttonHover = QColor(0xe9, 0xec, 0xf0);
    t.buttonPressed = QColor(0xdc, 0xe0, 0xe6);
    t.border = QColor(0xd4, 0xd8, 0xde);
    t.borderStrong = QColor(0x9a, 0xa1, 0xab);
    t.text = QColor(0x1f, 0x23, 0x28);
    t.mutedText = QColor(0x65, 0x6d, 0x76);
    t.disabledText = QColor(0xa0, 0xa6, 0xae);
    t.accent = QColor(0x25, 0x63, 0xeb);
    t.accentHover = QColor(0x1d, 0x55, 0xd6);
    t.accentPressed = QColor(0x1a, 0x4a, 0xbb);
    t.accentText = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0xdb, 0xe7, 0xfd);
    t.toolTip = QColor(0x2b, 0x2f, 0x36);
    t.toolTipText = QColor(0xf3, 0xf4, 0xf6);
    t.link = QColor(0x1d, 0x5b, 0xd8);
    return t;
}

ThemeColors darkTheme() {
    ThemeColors t;
    t.dark = true;
    t.window = QColor(0x1e, 0x1f, 0x23);
    t.surface = QColor(0x25, 0x27, 0x2c);
    t.field = QColor(0x2a, 0x2c, 0x32);
    t.alternate = QColor(0x26, 0x28, 0x2d);
    t.button = QColor(0x31, 0x34, 0x3b);
    t.buttonHover = QColor(0x3a, 0x3e, 0x46);
    t.buttonPressed = QColor(0x44, 0x48, 0x51);
    t.border = QColor(0x3a, 0x3d, 0x45);
    t.borderStrong = QColor(0x6b, 0x71, 0x7c);
    t.text = QColor(0xe6, 0xe8, 0xeb);
    t.mutedText = QColor(0x9a, 0xa0, 0xa9);
    t.disabledText = QColor(0x6a, 0x6f, 0x78);
    t.accent = QColor(0x3b, 0x82, 0xf6);
    t.accentHover = QColor(0x52, 0x91, 0xf7);
    t.accentPressed = QColor(0x2f, 0x6f, 0xdc);
    t.accentText = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0x24, 0x3a, 0x5e);
    t.toolTip = QColor(0x3a, 0x3d, 0x45);
    t.toolTipText = QColor(0xe6, 0xe8, 0xeb);
    t.link = QColor(0x6c, 0xa6, 0xfa);
    return t;
}

ThemeColors current = lightTheme();

/// The application's style sheet: what AppStyle leaves to Qt's style sheets (menus, tabs,
/// scroll bars, headers, tool tips, dock titles, the tool bar and the status bar).
QString styleSheet(const ThemeColors& t) {
    QString css = QStringLiteral(R"(
QMainWindow::separator { background: @window; width: 5px; height: 5px; }
QMainWindow::separator:hover { background: @accent; }
QSplitter::handle { background: @window; }
QSplitter::handle:hover { background: @accent; }

QToolBar { background: @surface; border: none; border-bottom: 1px solid @border;
           padding: 2px 6px; spacing: 2px; }
QToolBar::separator { background: @border; width: 1px; margin: 8px 6px; }

QStatusBar { background: @surface; border-top: 1px solid @border; color: @muted; }
QStatusBar::item { border: none; }

QDockWidget::title { background: @surface; padding: 6px 8px; border-bottom: 1px solid @border;
                     text-align: left; }

QMenuBar { background: @surface; border-bottom: 1px solid @border; padding: 1px 2px; }
QMenuBar::item { background: transparent; padding: 4px 9px; border-radius: 4px; }
QMenuBar::item:selected { background: @hover; }
QMenuBar::item:pressed { background: @pressed; }

QMenu { background: @field; border: 1px solid @border; padding: 4px; }
QMenu::item { padding: 5px 28px 5px 24px; border-radius: 4px; }
QMenu::item:selected { background: @accent; color: @accentText; }
QMenu::item:disabled { color: @disabled; background: transparent; }
QMenu::separator { height: 1px; background: @border; margin: 4px 6px; }

QToolTip { background: @tip; color: @tipText; border: 1px solid @tip; padding: 4px 6px;
           border-radius: 4px; }

QTabWidget::pane { border: 1px solid @border; border-radius: 6px; top: -1px;
                   background: @window; }
QTabBar { qproperty-drawBase: 0; }
QTabBar::tab { background: transparent; color: @muted; padding: 6px 12px; margin-right: 2px;
               border: none; border-bottom: 2px solid transparent; }
QTabBar::tab:hover { color: @text; border-bottom: 2px solid @borderStrong; }
QTabBar::tab:selected { color: @text; border-bottom: 2px solid @accent; }
QTabBar::tab:disabled { color: @disabled; }

QHeaderView { background: @surface; border: none; }
QHeaderView::section { background: @surface; color: @muted; border: none;
                       border-right: 1px solid @border; border-bottom: 1px solid @border;
                       padding: 4px 8px; }
QHeaderView::section:last { border-right: none; }
QTableCornerButton::section { background: @surface; border: none;
                              border-bottom: 1px solid @border; }

QScrollBar:vertical { background: transparent; width: 12px; margin: 0px; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 0px; }
QScrollBar::handle:vertical { background: @scroll; min-height: 28px; border-radius: 3px;
                              margin: 2px 3px; }
QScrollBar::handle:horizontal { background: @scroll; min-width: 28px; border-radius: 3px;
                                margin: 3px 2px; }
QScrollBar::handle:hover { background: @scrollHover; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; border: none;
                                             background: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QAbstractScrollArea::corner { background: transparent; }

QProgressBar { background: @hover; border: none; border-radius: 4px; text-align: center;
               color: @text; min-height: 8px; }
QProgressBar::chunk { background: @accent; border-radius: 4px; }
)");
    QColor scroll = t.borderStrong;
    scroll.setAlpha(t.dark ? 150 : 120);
    QColor scrollHover = t.borderStrong;
    scrollHover.setAlpha(230);
    const auto rgba = [](const QColor& c) {
        return QStringLiteral("rgba(%1, %2, %3, %4)")
            .arg(c.red())
            .arg(c.green())
            .arg(c.blue())
            .arg(c.alpha());
    };
    // Longest names first, so "@accentText" is not taken for "@accent".
    const std::pair<const char*, QString> colours[] = {
        {"@scrollHover", rgba(scrollHover)},
        {"@borderStrong", t.borderStrong.name()},
        {"@accentText", t.accentText.name()},
        {"@disabled", t.disabledText.name()},
        {"@pressed", t.buttonPressed.name()},
        {"@surface", t.surface.name()},
        {"@tipText", t.toolTipText.name()},
        {"@window", t.window.name()},
        {"@border", t.border.name()},
        {"@accent", t.accent.name()},
        {"@scroll", rgba(scroll)},
        {"@field", t.field.name()},
        {"@hover", t.buttonHover.name()},
        {"@muted", t.mutedText.name()},
        {"@text", t.text.name()},
        {"@tip", t.toolTip.name()},
    };
    for (const auto& [name, value] : colours) {
        css.replace(QLatin1String(name), value);
    }
    return css;
}

bool systemIsDark() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
    return false;
#endif
}

} // namespace

ColorSchemeChoice chosenColorScheme() {
    const QString value = QSettings().value(kKey).toString();
    return value == QLatin1String("light")  ? ColorSchemeChoice::Light
           : value == QLatin1String("dark") ? ColorSchemeChoice::Dark
                                            : ColorSchemeChoice::System;
}

void setChosenColorScheme(ColorSchemeChoice choice) {
    QSettings().setValue(kKey, choice == ColorSchemeChoice::Light  ? QStringLiteral("light")
                               : choice == ColorSchemeChoice::Dark ? QStringLiteral("dark")
                                                                   : QStringLiteral("system"));
}

QPalette themePalette(const ThemeColors& t) {
    QPalette p;
    p.setColor(QPalette::Window, t.window);
    p.setColor(QPalette::WindowText, t.text);
    p.setColor(QPalette::Base, t.field);
    p.setColor(QPalette::AlternateBase, t.alternate);
    p.setColor(QPalette::ToolTipBase, t.toolTip);
    p.setColor(QPalette::ToolTipText, t.toolTipText);
    p.setColor(QPalette::PlaceholderText, t.mutedText);
    p.setColor(QPalette::Text, t.text);
    p.setColor(QPalette::Button, t.button);
    p.setColor(QPalette::ButtonText, t.text);
    p.setColor(QPalette::BrightText, t.dark ? QColor(Qt::white) : QColor(Qt::black));
    // The bevel roles: Midlight is the hover colour (style sheets use palette(midlight)).
    p.setColor(QPalette::Light, t.dark ? t.buttonPressed : QColor(Qt::white));
    p.setColor(QPalette::Midlight, t.buttonHover);
    p.setColor(QPalette::Mid, t.border);
    p.setColor(QPalette::Dark, t.borderStrong);
    p.setColor(QPalette::Shadow, t.dark ? QColor(0, 0, 0) : QColor(0x60, 0x66, 0x70));
    p.setColor(QPalette::Highlight, t.accent);
    p.setColor(QPalette::HighlightedText, t.accentText);
    p.setColor(QPalette::Link, t.link);
    p.setColor(QPalette::LinkVisited, t.link);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    p.setColor(QPalette::Accent, t.accent);
#endif
    // A selection in a view without the focus: the soft accent, text as usual.
    p.setColor(QPalette::Inactive, QPalette::Highlight, t.accentSoft);
    p.setColor(QPalette::Inactive, QPalette::HighlightedText, t.text);
    for (QPalette::ColorRole role :
         {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText}) {
        p.setColor(QPalette::Disabled, role, t.disabledText);
    }
    p.setColor(QPalette::Disabled, QPalette::Base, t.window);
    p.setColor(QPalette::Disabled, QPalette::Button, t.window);
    p.setColor(QPalette::Disabled, QPalette::Highlight, t.buttonPressed);
    return p;
}

const ThemeColors& currentTheme() {
    return current;
}

void applyColorScheme(ColorSchemeChoice choice) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // The platform's window frames follow (a dark title bar on Windows).
    QGuiApplication::styleHints()->setColorScheme(
        choice == ColorSchemeChoice::Light  ? Qt::ColorScheme::Light
        : choice == ColorSchemeChoice::Dark ? Qt::ColorScheme::Dark
                                            : Qt::ColorScheme::Unknown);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // While the choice is System, the interface follows the system's mode as it changes.
    static bool following = false;
    if (!following) {
        following = true;
        QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, qApp,
                         [](Qt::ColorScheme) {
                             if (chosenColorScheme() == ColorSchemeChoice::System) {
                                 const bool dark = systemIsDark();
                                 if (dark != current.dark) {
                                     applyColorScheme(ColorSchemeChoice::System);
                                 }
                             }
                         });
    }
#endif
    const bool dark = choice == ColorSchemeChoice::Dark ||
                      (choice == ColorSchemeChoice::System && systemIsDark());
    current = dark ? darkTheme() : lightTheme();
    QApplication::setPalette(themePalette(current));
    qApp->setStyleSheet(styleSheet(current));
}

bool darkInterface() {
    const QPalette p = QApplication::palette();
    return p.color(QPalette::Window).lightness() < p.color(QPalette::WindowText).lightness();
}

} // namespace ocam::gui
