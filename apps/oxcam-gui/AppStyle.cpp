// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppStyle.hpp"

#include "Appearance.hpp"
#include "ToolTips.hpp"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QIcon>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPushButton>
#include <QStyleFactory>
#include <QStyleOption>
#include <algorithm>
#include <utility>

namespace ocam::gui {
namespace {

/// A rectangle's outline on the pixel grid, for a 1 px pen.
QRectF inset(const QRect& r) {
    return QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5);
}

/// A box with rounded corners; an invalid colour leaves out the fill or the border.
void roundedBox(QPainter* p, const QRectF& r, const QColor& fill, const QColor& border,
                double radius = kCornerRadius) {
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(border.isValid() ? QPen(border, 1.0) : QPen(Qt::NoPen));
    p->setBrush(fill.isValid() ? QBrush(fill) : QBrush(Qt::NoBrush));
    p->drawRoundedRect(r, radius, radius);
    p->restore();
}

/// A chevron (an open arrow head) pointing that way, centred in r, at most size wide.
void chevron(QPainter* p, const QRectF& r, Qt::ArrowType direction, const QColor& colour,
             double size) {
    size = std::min({size, r.width() - 2.0, r.height() - 2.0});
    if (size < 3.0) {
        return;
    }
    const QPointF c = r.center();
    const double a = size / 2.0; // half the width
    const double b = size / 4.0; // half the depth
    QPointF points[3];
    switch (direction) {
    case Qt::UpArrow:
        points[0] = {c.x() - a, c.y() + b};
        points[1] = {c.x(), c.y() - b};
        points[2] = {c.x() + a, c.y() + b};
        break;
    case Qt::LeftArrow:
        points[0] = {c.x() + b, c.y() - a};
        points[1] = {c.x() - b, c.y()};
        points[2] = {c.x() + b, c.y() + a};
        break;
    case Qt::RightArrow:
        points[0] = {c.x() - b, c.y() - a};
        points[1] = {c.x() + b, c.y()};
        points[2] = {c.x() - b, c.y() + a};
        break;
    default:
        points[0] = {c.x() - a, c.y() - b};
        points[1] = {c.x(), c.y() + b};
        points[2] = {c.x() + a, c.y() - b};
        break;
    }
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(QPen(colour, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->setBrush(Qt::NoBrush);
    p->drawPolyline(points, 3);
    p->restore();
}

/// A check mark in r.
void checkMark(QPainter* p, const QRectF& r, const QColor& colour, double width) {
    QPainterPath path;
    path.moveTo(r.left() + r.width() * 0.22, r.top() + r.height() * 0.53);
    path.lineTo(r.left() + r.width() * 0.42, r.top() + r.height() * 0.72);
    path.lineTo(r.left() + r.width() * 0.78, r.top() + r.height() * 0.30);
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(QPen(colour, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->setBrush(Qt::NoBrush);
    p->drawPath(path);
    p->restore();
}

/// A square of side at most limit, centred in r.
QRectF centredSquare(const QRect& r, double limit) {
    const double side = std::min({limit, double(r.width()), double(r.height())}) - 1.0;
    return QRectF(r.center().x() + 0.5 - side / 2.0, r.center().y() + 0.5 - side / 2.0, side, side);
}

bool enabled(const QStyleOption* o) {
    return o->state & QStyle::State_Enabled;
}
bool hovered(const QStyleOption* o) {
    return (o->state & QStyle::State_MouseOver) && enabled(o);
}
bool focused(const QStyleOption* o) {
    return (o->state & QStyle::State_HasFocus) && enabled(o);
}

/// The property that marks a primary button (setPrimaryButton).
constexpr const char* kPrimaryProperty = "ocamPrimary";

bool primary(const QWidget* widget) {
    return widget && widget->property(kPrimaryProperty).toBool();
}

/// A dock title bar's close and float buttons, drawn in the text colour so they show on dark
/// themes as well as light.
QIcon drawnTitleButton(bool close) {
    QIcon icon;
    const QColor normal = QApplication::palette().color(QPalette::WindowText);
    const QColor active = QApplication::palette().color(QPalette::Highlight).lighter(150);
    for (const int size : {12, 16, 20, 24, 32}) {
        for (const auto& [mode, colour] :
             {std::pair{QIcon::Normal, normal}, std::pair{QIcon::Active, active}}) {
            QPixmap pixmap(size, size);
            pixmap.fill(Qt::transparent);
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(colour, std::max(1.4, size / 9.0), Qt::SolidLine, Qt::RoundCap));
            const double m = size * 0.25;
            if (close) {
                painter.drawLine(QPointF(m, m), QPointF(size - m, size - m));
                painter.drawLine(QPointF(size - m, m), QPointF(m, size - m));
            } else {
                // Two overlapping windows: detach / float.
                const double w = size * 0.42;
                painter.drawRect(QRectF(m + size * 0.12, m, w, w));
                painter.drawRect(QRectF(m, m + size * 0.12, w, w));
            }
            painter.end();
            icon.addPixmap(pixmap, mode);
        }
    }
    return icon;
}

} // namespace

void setPrimaryButton(QPushButton* button) {
    button->setProperty(kPrimaryProperty, true);
    button->update();
}

AppStyle::AppStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}

QPalette AppStyle::standardPalette() const {
    return themePalette(currentTheme());
}

void AppStyle::polish(QWidget* widget) {
    QProxyStyle::polish(widget);
    if (auto* view = qobject_cast<QAbstractItemView*>(widget)) {
        // Rows show where the pointer is.
        view->viewport()->setAttribute(Qt::WA_Hover);
    }
    if (auto* edit = qobject_cast<QLineEdit*>(widget)) {
        // Text clear of the rounded frame, except in spin and combo boxes (their own margins).
        if (!qobject_cast<QAbstractSpinBox*>(widget->parentWidget()) &&
            !qobject_cast<QComboBox*>(widget->parentWidget()) && edit->hasFrame()) {
            edit->setTextMargins(3, 0, 3, 0);
        }
    }
}

void AppStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                             QPainter* painter, const QWidget* widget) const {
    const ThemeColors& t = currentTheme();
    switch (element) {
    case PE_FrameFocusRect:
        // Focus shows as the accent border of the field or button instead.
        return;

    case PE_PanelButtonCommand:
    case PE_PanelButtonBevel: {
        const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
        const bool isDefault = button && (button->features & QStyleOptionButton::DefaultButton);
        const bool flat = button && (button->features & QStyleOptionButton::Flat);
        const bool down = option->state & State_Sunken;
        const bool checked = option->state & State_On;
        QColor fill;
        QColor border;
        if (!enabled(option)) {
            fill = flat ? QColor() : t.window;
            border = flat ? QColor() : t.border;
        } else if (primary(widget)) {
            // The window's main action: filled with the accent colour, a darker edge when focused.
            fill = down ? t.accentPressed : hovered(option) ? t.accentHover : t.accent;
            border = focused(option) ? t.accentPressed : fill;
        } else {
            fill = down              ? t.buttonPressed
                   : checked         ? t.accentSoft
                   : hovered(option) ? t.buttonHover
                   : flat            ? QColor()
                                     : t.button;
            // Qt makes the focused button the default: an accent outline, not a fill, so the
            // highlight does not wander as the focus moves.
            border = checked || isDefault || focused(option) ? t.accent
                     : flat                                  ? QColor()
                                                             : t.border;
        }
        if (fill.isValid() || border.isValid()) {
            roundedBox(painter, inset(option->rect), fill, border);
        }
        return;
    }

    case PE_PanelButtonTool: {
        const bool autoRaise = option->state & State_AutoRaise;
        const bool down = option->state & State_Sunken;
        const bool checked = option->state & State_On;
        QColor fill;
        QColor border;
        if (down && enabled(option)) {
            fill = t.buttonPressed;
        } else if (checked) {
            fill = t.accentSoft;
        } else if (hovered(option)) {
            fill = t.buttonHover;
        } else if (!autoRaise) {
            fill = enabled(option) ? t.button : t.window;
        }
        if (!autoRaise) {
            border = checked ? t.accent : t.border;
        }
        if (fill.isValid() || border.isValid()) {
            roundedBox(painter, inset(option->rect), fill, border);
        }
        return;
    }
    case PE_FrameButtonTool:
        return; // drawn with the panel

    case PE_PanelLineEdit: {
        // Spin and combo boxes draw their fields themselves.
        if (widget && (qobject_cast<const QAbstractSpinBox*>(widget->parentWidget()) ||
                       qobject_cast<const QComboBox*>(widget->parentWidget()))) {
            return;
        }
        const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
        const bool readOnly = option->state & State_ReadOnly;
        const QColor fill = enabled(option) && !readOnly ? t.field : t.window;
        if (frame && frame->lineWidth > 0) {
            roundedBox(painter, inset(option->rect), fill,
                       focused(option) && !readOnly ? t.accent : t.border);
        } else {
            painter->fillRect(option->rect, option->palette.brush(QPalette::Base));
        }
        return;
    }
    case PE_FrameLineEdit:
        return; // drawn with the panel

    case PE_IndicatorCheckBox:
    case PE_IndicatorItemViewItemCheck: {
        const QRectF box = centredSquare(option->rect, 16.0);
        const bool on = option->state & State_On;
        const bool partial = option->state & State_NoChange;
        QColor fill;
        QColor border;
        if (on || partial) {
            fill = !enabled(option) ? t.borderStrong : hovered(option) ? t.accentHover : t.accent;
            border = focused(option) ? t.accentPressed : fill;
        } else {
            fill = enabled(option) ? t.field : t.window;
            border = !enabled(option)                     ? t.border
                     : hovered(option) || focused(option) ? t.accent
                                                          : t.borderStrong;
        }
        roundedBox(painter, box, fill, border, 3.5);
        if (on) {
            checkMark(painter, box, t.accentText, std::max(1.6, box.width() / 8.0));
        } else if (partial) {
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(QPen(t.accentText, 1.8, Qt::SolidLine, Qt::RoundCap));
            const double y = box.center().y();
            painter->drawLine(QPointF(box.left() + box.width() * 0.28, y),
                              QPointF(box.right() - box.width() * 0.28, y));
            painter->restore();
        }
        return;
    }

    case PE_IndicatorRadioButton: {
        const QRectF circle = centredSquare(option->rect, 16.0);
        const bool on = option->state & State_On;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        if (on) {
            const QColor fill = !enabled(option)  ? t.borderStrong
                                : hovered(option) ? t.accentHover
                                                  : t.accent;
            painter->setPen(QPen(fill, 1.0));
            painter->setBrush(fill);
            painter->drawEllipse(circle);
            painter->setPen(Qt::NoPen);
            painter->setBrush(t.accentText);
            const double r = circle.width() * 0.2;
            painter->drawEllipse(circle.center(), r, r);
        } else {
            painter->setPen(QPen(!enabled(option)                     ? t.border
                                 : hovered(option) || focused(option) ? t.accent
                                                                      : t.borderStrong,
                                 1.0));
            painter->setBrush(enabled(option) ? t.field : t.window);
            painter->drawEllipse(circle);
        }
        painter->restore();
        return;
    }

    case PE_IndicatorMenuCheckMark: {
        const QColor colour = option->state & State_Selected
                                  ? option->palette.color(QPalette::HighlightedText)
                                  : option->palette.color(QPalette::Text);
        checkMark(painter, centredSquare(option->rect, 14.0), colour, 1.6);
        return;
    }

    case PE_IndicatorArrowUp:
    case PE_IndicatorArrowDown:
    case PE_IndicatorArrowLeft:
    case PE_IndicatorArrowRight: {
        const Qt::ArrowType direction = element == PE_IndicatorArrowUp     ? Qt::UpArrow
                                        : element == PE_IndicatorArrowDown ? Qt::DownArrow
                                        : element == PE_IndicatorArrowLeft ? Qt::LeftArrow
                                                                           : Qt::RightArrow;
        const QColor colour =
            enabled(option) ? option->palette.color(QPalette::ButtonText) : t.disabledText;
        chevron(painter, QRectF(option->rect), direction, colour,
                std::min(option->rect.width(), option->rect.height()) * 0.55);
        return;
    }

    case PE_IndicatorBranch: {
        if (option->state & State_Children) {
            const bool open = option->state & State_Open;
            const bool rtl = option->direction == Qt::RightToLeft;
            chevron(painter, QRectF(option->rect),
                    open  ? Qt::DownArrow
                    : rtl ? Qt::LeftArrow
                          : Qt::RightArrow,
                    hovered(option) ? t.text : t.mutedText, 8.0);
        }
        return;
    }

    case PE_PanelItemViewItem:
        if (hovered(option) && !(option->state & State_Selected)) {
            painter->fillRect(option->rect, t.buttonHover);
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;

    case PE_FrameGroupBox:
        roundedBox(painter, inset(option->rect), QColor(), t.border, 6.0);
        return;

    case PE_Frame: {
        // Views and other styled frames: one thin line.
        painter->save();
        painter->setPen(QPen(t.border, 1.0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5));
        painter->restore();
        return;
    }

    default:
        break;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void AppStyle::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                           const QWidget* widget) const {
    if (element == CE_PushButtonLabel && primary(widget) && enabled(option)) {
        // Text on the accent colour.
        if (const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option)) {
            QStyleOptionButton onAccent = *button;
            onAccent.palette.setColor(QPalette::ButtonText, currentTheme().accentText);
            QProxyStyle::drawControl(element, &onAccent, painter, widget);
            return;
        }
    }
    if (element == CE_ComboBoxLabel) {
        // A combo box too narrow for its choice shows the start of it, cut at the end, never
        // in the middle.
        const auto* box = qstyleoption_cast<const QStyleOptionComboBox*>(option);
        if (box && !box->editable) {
            QStyleOptionComboBox cut = *box;
            const QRect field = subControlRect(CC_ComboBox, box, SC_ComboBoxEditField, widget);
            int room = field.width() - 6;
            if (!box->currentIcon.isNull()) {
                room -= box->iconSize.width() + 4;
            }
            cut.currentText =
                box->fontMetrics.elidedText(box->currentText, Qt::ElideRight, std::max(room, 0));
            QProxyStyle::drawControl(element, &cut, painter, widget);
            return;
        }
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

void AppStyle::drawComplexControl(ComplexControl control, const QStyleOptionComplex* option,
                                  QPainter* painter, const QWidget* widget) const {
    const ThemeColors& t = currentTheme();
    switch (control) {
    case CC_ComboBox: {
        const auto* box = qstyleoption_cast<const QStyleOptionComboBox*>(option);
        if (!box) {
            break;
        }
        const bool open = option->state & State_On;
        const QColor fill = !enabled(option)  ? t.window
                            : box->editable   ? t.field
                            : open            ? t.buttonPressed
                            : hovered(option) ? t.buttonHover
                                              : t.button;
        if (box->frame) {
            roundedBox(painter, inset(option->rect), fill,
                       focused(option) || (open && enabled(option)) ? t.accent : t.border);
        } else {
            painter->fillRect(option->rect, fill);
        }
        if (box->subControls & SC_ComboBoxArrow) {
            const QRect arrow = subControlRect(CC_ComboBox, box, SC_ComboBoxArrow, widget);
            chevron(painter, QRectF(arrow), Qt::DownArrow,
                    enabled(option) ? t.mutedText : t.disabledText, 8.0);
        }
        return;
    }

    case CC_SpinBox: {
        const auto* spin = qstyleoption_cast<const QStyleOptionSpinBox*>(option);
        if (!spin) {
            break;
        }
        const bool readOnly = option->state & State_ReadOnly;
        const QColor fill = enabled(option) && !readOnly ? t.field : t.window;
        if (spin->frame) {
            roundedBox(painter, inset(option->rect), fill,
                       focused(option) && !readOnly ? t.accent : t.border);
        } else {
            painter->fillRect(option->rect, fill);
        }
        if (spin->buttonSymbols == QAbstractSpinBox::NoButtons) {
            return;
        }
        for (const SubControl part : {SC_SpinBoxUp, SC_SpinBoxDown}) {
            const bool up = part == SC_SpinBoxUp;
            const QRect r = subControlRect(CC_SpinBox, spin, part, widget);
            const bool can =
                enabled(option) && (spin->stepEnabled & (up ? QAbstractSpinBox::StepUpEnabled
                                                            : QAbstractSpinBox::StepDownEnabled));
            const bool active = can && (spin->activeSubControls & part);
            if (active && (option->state & (State_Sunken | State_MouseOver))) {
                roundedBox(painter, QRectF(r).adjusted(1.5, up ? 1.5 : 0.5, -1.5, up ? -0.5 : -1.5),
                           option->state & State_Sunken ? t.buttonPressed : t.buttonHover, QColor(),
                           3.0);
            }
            const QColor colour = !can ? t.disabledText : active ? t.text : t.mutedText;
            if (spin->buttonSymbols == QAbstractSpinBox::PlusMinus) {
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing);
                painter->setPen(QPen(colour, 1.5, Qt::SolidLine, Qt::RoundCap));
                const QPointF c = QRectF(r).center();
                const double a = std::min({3.5, r.width() / 3.0, r.height() / 3.0});
                painter->drawLine(QPointF(c.x() - a, c.y()), QPointF(c.x() + a, c.y()));
                if (up) {
                    painter->drawLine(QPointF(c.x(), c.y() - a), QPointF(c.x(), c.y() + a));
                }
                painter->restore();
            } else {
                chevron(painter, QRectF(r), up ? Qt::UpArrow : Qt::DownArrow, colour, 7.0);
            }
        }
        return;
    }

    case CC_Slider: {
        const auto* slider = qstyleoption_cast<const QStyleOptionSlider*>(option);
        if (!slider) {
            break;
        }
        if (slider->subControls & SC_SliderTickmarks) {
            QStyleOptionSlider ticks = *slider;
            ticks.subControls = SC_SliderTickmarks;
            QProxyStyle::drawComplexControl(control, &ticks, painter, widget);
        }
        const bool horizontal = slider->orientation == Qt::Horizontal;
        const QRect groove = subControlRect(CC_Slider, slider, SC_SliderGroove, widget);
        const QRect handle = subControlRect(CC_Slider, slider, SC_SliderHandle, widget);
        const QPointF centre = QRectF(handle).center();
        if (slider->subControls & SC_SliderGroove) {
            constexpr double kTrack = 4.0;
            const QRectF track =
                horizontal ? QRectF(groove.left() + 1, QRectF(groove).center().y() - kTrack / 2,
                                    groove.width() - 2, kTrack)
                           : QRectF(QRectF(groove).center().x() - kTrack / 2, groove.top() + 1,
                                    kTrack, groove.height() - 2);
            roundedBox(painter, track, t.dark ? t.buttonPressed : t.border, QColor(), 2.0);
            // The part from the minimum to the handle, in the accent colour.
            QRectF done = track;
            if (horizontal) {
                if (slider->upsideDown) {
                    done.setLeft(centre.x());
                } else {
                    done.setRight(centre.x());
                }
            } else if (slider->upsideDown) {
                done.setTop(centre.y());
            } else {
                done.setBottom(centre.y());
            }
            roundedBox(painter, done, enabled(option) ? t.accent : t.borderStrong, QColor(), 2.0);
        }
        if (slider->subControls & SC_SliderHandle) {
            const double d = std::min({double(handle.width()), double(handle.height()), 16.0});
            const bool pressed =
                (slider->activeSubControls & SC_SliderHandle) && (option->state & State_Sunken);
            const bool over = (slider->activeSubControls & SC_SliderHandle) && hovered(option);
            const QColor fill = !enabled(option) ? t.borderStrong
                                : pressed        ? t.accentPressed
                                : over           ? t.accentHover
                                                 : t.accent;
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(QPen(t.field, 2.0));
            painter->setBrush(fill);
            painter->drawEllipse(centre, d / 2.0 - 1.0, d / 2.0 - 1.0);
            painter->restore();
        }
        return;
    }

    default:
        break;
    }
    QProxyStyle::drawComplexControl(control, option, painter, widget);
}

QSize AppStyle::sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& size,
                                 const QWidget* widget) const {
    QSize s = QProxyStyle::sizeFromContents(type, option, size, widget);
    switch (type) {
    case CT_PushButton:
        s.setHeight(std::max(s.height(), 28));
        s.rwidth() += 6;
        break;
    case CT_LineEdit:
    case CT_SpinBox:
    case CT_ComboBox:
        s.setHeight(std::max(s.height(), 26));
        break;
    case CT_ItemViewItem:
        s.rheight() += 4;
        break;
    default:
        break;
    }
    return s;
}

int AppStyle::pixelMetric(PixelMetric metric, const QStyleOption* option,
                          const QWidget* widget) const {
    switch (metric) {
    case PM_IndicatorWidth:
    case PM_IndicatorHeight:
    case PM_ExclusiveIndicatorWidth:
    case PM_ExclusiveIndicatorHeight:
        return 16;
    case PM_CheckBoxLabelSpacing:
    case PM_RadioButtonLabelSpacing:
        return 7;
    default:
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
}

int AppStyle::styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                        QStyleHintReturn* returnData) const {
    switch (hint) {
    case SH_ToolTip_WakeUpDelay:
        return kToolTipDelay;
    case SH_DialogButtonBox_ButtonsHaveIcons:
    case SH_UnderlineShortcut: // mnemonics work, without underlines everywhere
        return 0;
    case SH_ItemView_ShowDecorationSelected:
        return 1; // the selection spans the whole row, branch arrows included
    default:
        return QProxyStyle::styleHint(hint, option, widget, returnData);
    }
}

QIcon AppStyle::standardIcon(StandardPixmap icon, const QStyleOption* option,
                             const QWidget* widget) const {
    switch (icon) {
    case SP_TitleBarCloseButton:
    case SP_DockWidgetCloseButton:
        return drawnTitleButton(true);
    case SP_TitleBarNormalButton:
        return drawnTitleButton(false);
    default:
        return QProxyStyle::standardIcon(icon, option, widget);
    }
}

} // namespace ocam::gui
