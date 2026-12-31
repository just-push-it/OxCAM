// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// OxCAM's widget style: Qt's Fusion style, the same on every platform, with flat buttons and
// fields with rounded corners, an accent-coloured focus ring, check boxes and sliders in the
// accent colour, and chevron arrows, all in the colours of the current theme (Appearance).
// Menus, tabs, scroll bars and the like are in the application's style sheet (Appearance.cpp).
// A window's main action (Select, beside Close) is a primary button: filled with the accent
// colour (setPrimaryButton).

#pragma once

#include <QProxyStyle>

class QPushButton;

namespace ocam::gui {

/// Makes `button` its window's primary action: drawn filled with the accent colour. It does not
/// make it the default button (QPushButton::setDefault), which Enter presses.
void setPrimaryButton(QPushButton* button);

class AppStyle : public QProxyStyle {
public:
    AppStyle();

    QPalette standardPalette() const override;
    void polish(QWidget* widget) override;
    using QProxyStyle::polish;

    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget) const override;
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget) const override;
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option,
                            QPainter* painter, const QWidget* widget) const override;
    QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& size,
                           const QWidget* widget) const override;
    int pixelMetric(PixelMetric metric, const QStyleOption* option,
                    const QWidget* widget) const override;
    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                  QStyleHintReturn* returnData) const override;
    QIcon standardIcon(StandardPixmap icon, const QStyleOption* option,
                       const QWidget* widget) const override;
};

} // namespace ocam::gui
