// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WorkholdingLengths.hpp"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <string>

namespace ocam::gui {

double mmPer(LengthUnit unit) {
    return toMm(1.0, unit);
}

LengthField::LengthField(LengthUnit unit, double minMm, double maxMm, int mmDecimals,
                         int inchDecimals)
    : UnitSpinBox(Quantity::Length, lengthUnitText(unit)), factor_(mmPer(unit)) {
    const bool inch = unit == LengthUnit::Inch;
    setRange(minMm / factor_, maxMm / factor_);
    setDecimals(inch ? inchDecimals : mmDecimals);
    setKeyboardTracking(false);
    setSingleStep(inch ? 0.01 : 1.0);
    setTrailingZeros(!inch);
    connect(this, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (v != shown_) {
            exact_.reset();
        }
    });
}

void LengthField::setMm(double mm) {
    exact_ = mm;
    // As the field rounds it: its own signal reads mm() already.
    shown_ =
        std::clamp(QString::number(mm / factor_, 'f', decimals()).toDouble(), minimum(), maximum());
    setValue(shown_);
}

void setMm(QDoubleSpinBox* field, double mm) {
    static_cast<LengthField*>(field)->setMm(mm);
}

double mmOf(const QDoubleSpinBox* field) {
    return static_cast<const LengthField*>(field)->mm();
}

QString tableLength(double mm, LengthUnit unit) {
    if (unit == LengthUnit::Millimeter) {
        return QString::number(mm, 'g', 10);
    }
    const double inches = mm / mmPer(unit);
    if (inches != 0.0 && std::abs(inches) < 5e-7) {
        return QString::number(inches, 'g', 6); // not 0
    }
    QString text = QString::number(inches, 'f', 6);
    while (text.endsWith(QLatin1Char('0'))) {
        text.chop(1);
    }
    if (text.endsWith(QLatin1Char('.'))) {
        text.chop(1);
    }
    return text;
}

std::optional<double> typedLength(const QString& text, LengthUnit unit) {
    const QString typed = text.trimmed();
    bool isNumber = false;
    double value = typed.toDouble(&isNumber); // 1e2 too
    double scale = mmPer(unit);
    if (!isNumber) {
        const std::string all = typed.toStdString();
        const std::size_t digits = numberLength(all);
        const TypedValue one = readTypedValue("1 " + all.substr(digits), Quantity::Length, "mm", 9);
        if (digits == 0 || one.state != TypedState::Acceptable) {
            return std::nullopt;
        }
        value = QString::fromStdString(all.substr(0, digits)).toDouble();
        scale = one.value;
    }
    return std::isfinite(value) ? std::optional(value * scale) : std::nullopt;
}

LengthEntry slotEntry(double along, double across, LengthUnit unit) {
    QString text = tableLength(along, unit);
    if (across != 0.0) {
        text += QLatin1Char(':') + tableLength(across, unit);
    }
    return {text, std::pair{along, across}};
}

bool isThickness(const LengthEntry& entry) {
    return entry.mm && entry.mm->first > 0.0 && !entry.text.contains(QLatin1Char(':'));
}

QString entriesText(const std::vector<LengthEntry>& entries) {
    QStringList texts;
    for (const LengthEntry& entry : entries) {
        texts << entry.text;
    }
    return texts.join(QStringLiteral(", "));
}

std::vector<LengthEntry> readEntries(const std::vector<LengthEntry>& before, const QString& text,
                                     LengthUnit unit) {
    // None for an empty text; an empty one between commas is an entry, and no length.
    const QStringList texts =
        text.trimmed().isEmpty() ? QStringList() : text.split(QLatin1Char(','));
    const auto n = static_cast<std::size_t>(texts.size());
    std::vector<LengthEntry> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        out[i].text = texts[static_cast<qsizetype>(i)].trimmed();
    }
    const std::size_t most = std::min(n, before.size());
    std::size_t front = 0;
    while (front < most && out[front].text == before[front].text) {
        out[front] = before[front];
        ++front;
    }
    std::size_t back = 0;
    while (front + back < most && out[n - 1 - back].text == before[before.size() - 1 - back].text) {
        out[n - 1 - back] = before[before.size() - 1 - back];
        ++back;
    }
    for (std::size_t i = front; i + back < n; ++i) {
        const QStringList parts = out[i].text.split(QLatin1Char(':'));
        const auto along = typedLength(parts[0], unit);
        const auto across = parts.size() < 2 ? std::optional(0.0) : typedLength(parts[1], unit);
        if (parts.size() < 3 && along && across) {
            out[i].mm = std::pair{*along, *across};
        }
    }
    return out;
}

QString inUnit(const QString& message, LengthUnit unit) {
    if (unit == LengthUnit::Millimeter) {
        return message;
    }
    static const QRegularExpression lengths(
        QStringLiteral("(-?\\d+\\.\\d{3})(?: to (-?\\d+\\.\\d{3}))? mm\\b"));
    QString out;
    qsizetype done = 0;
    for (auto it = lengths.globalMatch(message); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += message.mid(done, m.capturedStart() - done);
        if (m.capturedLength(2) > 0) {
            out += formatLength(m.captured(1).toDouble(), unit, false) + QStringLiteral(" to ") +
                   formatLength(m.captured(2).toDouble(), unit);
        } else {
            out += formatLength(m.captured(1).toDouble(), unit);
        }
        done = m.capturedEnd();
    }
    return out + message.mid(done);
}

QString openingText(double mm, LengthUnit unit) {
    return QString::number(mm / mmPer(unit), 'f', unit == LengthUnit::Inch ? 3 : 1) +
           lengthSuffix(unit);
}

} // namespace ocam::gui
