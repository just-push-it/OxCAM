// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Appearance.hpp"

#include <QApplication>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>

namespace ocam::gui {
namespace {

const QString kKey = QStringLiteral("colorScheme");

/// A dark palette for styles that have none of their own (Fusion on a platform that cannot
/// switch), close to the platforms' dark modes.
QPalette darkPalette() {
    QPalette p;
    const QColor window(45, 45, 48);
    const QColor base(30, 30, 32);
    const QColor text(230, 230, 230);
    const QColor disabled(130, 130, 130);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, window);
    p.setColor(QPalette::ToolTipBase, QColor(60, 60, 64));
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, disabled);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, window);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Light, QColor(70, 70, 74));
    p.setColor(QPalette::Midlight, QColor(60, 60, 64));
    p.setColor(QPalette::Mid, QColor(40, 40, 42));
    p.setColor(QPalette::Dark, QColor(25, 25, 27));
    p.setColor(QPalette::Shadow, Qt::black);
    p.setColor(QPalette::Highlight, QColor(42, 130, 218));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, QColor(90, 160, 240));
    for (QPalette::ColorRole role :
         {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText}) {
        p.setColor(QPalette::Disabled, role, disabled);
    }
    return p;
}

bool paletteIsDark(const QPalette& p) {
    return p.color(QPalette::Window).lightness() < p.color(QPalette::WindowText).lightness();
}

bool ownPalette = false; ///< The dark palette above is set (to undo when another is chosen).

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

void applyColorScheme(ColorSchemeChoice choice) {
    if (ownPalette) {
        // Back to the style's own colours before choosing again.
        QApplication::setPalette(QApplication::style()->standardPalette());
        ownPalette = false;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QGuiApplication::styleHints()->setColorScheme(
        choice == ColorSchemeChoice::Light  ? Qt::ColorScheme::Light
        : choice == ColorSchemeChoice::Dark ? Qt::ColorScheme::Dark
                                            : Qt::ColorScheme::Unknown);
#endif
    // Where the platform cannot switch: colours of the application's own.
    if (choice == ColorSchemeChoice::Dark && !paletteIsDark(QApplication::palette())) {
        QApplication::setPalette(darkPalette());
        ownPalette = true;
    } else if (choice == ColorSchemeChoice::Light && paletteIsDark(QApplication::palette())) {
        QStyle* fusion = QStyleFactory::create(QStringLiteral("Fusion"));
        QApplication::setPalette(fusion ? fusion->standardPalette() : QPalette(Qt::white));
        delete fusion;
        ownPalette = true;
    }
}

bool darkInterface() {
    return paletteIsDark(QApplication::palette());
}

} // namespace ocam::gui
