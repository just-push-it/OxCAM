// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppStartup.hpp"

#include "OpenCamSettings.hpp"
#include "OperationDefaults.hpp"
#include "ToolTips.hpp"
#include "Translations.hpp"
#include "WheelGuard.hpp"

#include <ocam/document/StepBodies.hpp>
#include <ocam/foundation/Version.hpp>

#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QProxyStyle>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleOption>
#include <algorithm>
#include <filesystem>
#include <utility>

namespace ocam::gui {

namespace {

/// The default style with dock title-bar buttons (close, float) drawn in the palette's text
/// colour, so they stay visible on dark themes, and tooltips that wait a little longer. A combo
/// box too narrow for its choice shows the start of it, cut at the end, never in the middle.
class AppStyle : public QProxyStyle {
public:
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget) const override {
        const auto* box = qstyleoption_cast<const QStyleOptionComboBox*>(option);
        if (element != CE_ComboBoxLabel || !box || box->editable) {
            QProxyStyle::drawControl(element, option, painter, widget);
            return;
        }
        QStyleOptionComboBox cut = *box;
        const QRect field = subControlRect(CC_ComboBox, box, SC_ComboBoxEditField, widget);
        int room = field.width() - 6;
        if (!box->currentIcon.isNull()) {
            room -= box->iconSize.width() + 4;
        }
        cut.currentText =
            box->fontMetrics.elidedText(box->currentText, Qt::ElideRight, std::max(room, 0));
        QProxyStyle::drawControl(element, &cut, painter, widget);
    }

    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
                  QStyleHintReturn* returnData) const override {
        return hint == SH_ToolTip_WakeUpDelay
                   ? kToolTipDelay
                   : QProxyStyle::styleHint(hint, option, widget, returnData);
    }

    QIcon standardIcon(StandardPixmap icon, const QStyleOption* option,
                       const QWidget* widget) const override {
        switch (icon) {
        case SP_TitleBarCloseButton:
        case SP_DockWidgetCloseButton:
            return drawn(true);
        case SP_TitleBarNormalButton:
            return drawn(false);
        default:
            return QProxyStyle::standardIcon(icon, option, widget);
        }
    }

private:
    static QIcon drawn(bool close) {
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
                painter.setPen(
                    QPen(colour, std::max(1.4, size / 9.0), Qt::SolidLine, Qt::RoundCap));
                const double m = size * 0.25;
                if (close) {
                    painter.drawLine(QPointF(m, m), QPointF(size - m, size - m));
                    painter.drawLine(QPointF(size - m, m), QPointF(m, size - m));
                } else {
                    // Two overlapping windows: detach / float.
                    const double w = size * 0.42;
                    painter.drawRect(QRectF(m + size * 0.12, m, w, w));
                    painter.fillRect(QRectF(m, m + size * 0.12, w, w), Qt::transparent);
                    painter.drawRect(QRectF(m, m + size * 0.12, w, w));
                }
                painter.end();
                icon.addPixmap(pixmap, mode);
            }
        }
        return icon;
    }
};

} // namespace

void prepareApplication() {
    QApplication::setStyle(new AppStyle);
    // The wheel changes a field only when it has the focus: scrolling a page does not.
    WheelGuard::install();
    QApplication::setApplicationName(QStringLiteral("OxCAM"));
    QApplication::setOrganizationName(QStringLiteral("OxCAM"));
    QApplication::setApplicationVersion(QString::fromUtf8(
        ocam::kVersionString.data(), static_cast<int>(ocam::kVersionString.size())));
    // The ox (docs/branding): window, taskbar and dialog icon. 16 and 24 px are a simpler
    // drawing that stays readable. On Linux the desktop file (oxcam.desktop) names it too.
    QIcon icon;
    for (const int size : {16, 24, 32, 48, 64, 128, 256}) {
        icon.addFile(QStringLiteral(":/icons/oxcam-%1.png").arg(size), QSize(size, size));
    }
    QApplication::setWindowIcon(icon);
    QGuiApplication::setDesktopFileName(QStringLiteral("oxcam"));
}

void configureApplication(QApplication& app, const AppOptions& options) {
    if (options.settingsDir) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, *options.settingsDir);
    }
    // Settings of their own (tests) leave the user's data folders alone.
    importOpenCamSettings(!options.settingsDir);
    // Meshes made from STEP parts, kept between sessions (a real machine loads in about 2 s
    // from STEP, 0.1 s from these). Always safe to delete.
    {
        const QString cache =
            options.settingsDir
                ? QDir(*options.settingsDir).filePath(QStringLiteral("step-meshes"))
                : QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
                      .filePath(QStringLiteral("step-meshes"));
        ocam::document::setStepMeshCacheFolder(std::filesystem::path(cache.toStdU16String()));
    }
    migrateOperationDefaults();
    installTranslations();
    installToolTipFormatting(app);
    if (options.colorScheme) {
        setChosenColorScheme(*options.colorScheme);
    }
    applyColorScheme(chosenColorScheme());
}

} // namespace ocam::gui
