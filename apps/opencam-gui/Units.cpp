// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Units.hpp"

#include <ocam/foundation/Formula.hpp>

#include <QAbstractItemView>
#include <QAction>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFocusEvent>
#include <QFormLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTimer>
#include <QToolTip>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace ocam::gui {
namespace {

constexpr double kMmPerInch = 25.4;
constexpr double kMmPerFoot = 304.8;

double factor(LengthUnit unit) {
    return unit == LengthUnit::Inch ? kMmPerInch : 1.0;
}

/// The locale's decimal point as the character readTypedValue reads.
char asciiDecimalPoint(const QLocale& locale) {
    const QString point = locale.decimalPoint();
    return point.size() == 1 && point.at(0).unicode() < 0x80
               ? static_cast<char>(point.at(0).unicode())
               : '.';
}

/// A field's text as UTF-8, with the locale's digits, signs and decimal point written as the
/// ASCII ones readTypedValue reads, and for each of its bytes the position in the text of the
/// character it came from (one more at the end: the text's length).
struct AsciiNumber {
    std::string text;
    std::vector<int> from;
};

AsciiNumber asciiNumber(const QString& text, const QLocale& locale) {
    struct Form {
        QString local;
        char ascii;
    };
    std::vector<Form> forms;
    for (int digit = 0; digit <= 9; ++digit) {
        forms.push_back({locale.toString(digit), static_cast<char>('0' + digit)});
    }
    forms.push_back({locale.negativeSign(), '-'});
    forms.push_back({locale.positiveSign(), '+'});
    forms.push_back({locale.decimalPoint(), asciiDecimalPoint(locale)});

    AsciiNumber out;
    int i = 0;
    while (i < text.size()) {
        bool mapped = false;
        for (const Form& form : forms) {
            if (!form.local.isEmpty() && QStringView(text).mid(i).startsWith(form.local)) {
                out.text.push_back(form.ascii);
                out.from.push_back(i);
                i += static_cast<int>(form.local.size());
                mapped = true;
                break;
            }
        }
        if (mapped) {
            continue;
        }
        // Anything else (the unit) is kept as it is.
        const int length = text.at(i).isHighSurrogate() && i + 1 < text.size() ? 2 : 1;
        const QByteArray utf8 = text.mid(i, length).toUtf8();
        out.text.append(utf8.constData(), static_cast<std::size_t>(utf8.size()));
        out.from.insert(out.from.end(), static_cast<std::size_t>(utf8.size()), i);
        i += length;
    }
    out.from.push_back(static_cast<int>(text.size()));
    return out;
}

} // namespace

LengthUnit preferredUnit() {
    return QSettings().value(QStringLiteral("defaultUnit"), QStringLiteral("mm")).toString() ==
                   QStringLiteral("in")
               ? LengthUnit::Inch
               : LengthUnit::Millimeter;
}

void setPreferredUnit(LengthUnit unit) {
    QSettings().setValue(QStringLiteral("defaultUnit"),
                         unit == LengthUnit::Inch ? QStringLiteral("in") : QStringLiteral("mm"));
}

QString lengthSuffix(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral(" in") : QStringLiteral(" mm");
}

int lengthDecimals(LengthUnit unit) {
    return unit == LengthUnit::Inch ? 4 : 3;
}

QString formatLength(double mm, LengthUnit unit, bool suffix) {
    const QString number = QString::number(mm / factor(unit), 'f', lengthDecimals(unit));
    return suffix ? number + lengthSuffix(unit) : number;
}

namespace {
LengthUnit otherUnit(LengthUnit unit) {
    return unit == LengthUnit::Inch ? LengthUnit::Millimeter : LengthUnit::Inch;
}
} // namespace

QString formatLengthBoth(double mm, LengthUnit unit) {
    return QStringLiteral("%1 (%2)").arg(formatLength(mm, unit), formatLength(mm, otherUnit(unit)));
}

QString formatAreaBoth(double mm2, LengthUnit unit) {
    return QStringLiteral("%1 (%2)").arg(formatArea(mm2, unit), formatArea(mm2, otherUnit(unit)));
}

QString formatArea(double mm2, LengthUnit unit) {
    const double f = factor(unit);
    return unit == LengthUnit::Inch ? QStringLiteral("%1 in²").arg(mm2 / (f * f), 0, 'f', 4)
                                    : QStringLiteral("%1 mm²").arg(mm2, 0, 'f', 3);
}

QString formatVolume(double mm3, LengthUnit unit) {
    const double f = factor(unit);
    return unit == LengthUnit::Inch ? QStringLiteral("%1 in³").arg(mm3 / (f * f * f), 0, 'f', 3)
                                    : QStringLiteral("%1 mm³").arg(mm3, 0, 'f', 1);
}

QString formatFeed(double mmPerSecond, LengthUnit unit) {
    const double perMinute = mmPerSecond * 60.0 / factor(unit);
    return unit == LengthUnit::Inch ? QStringLiteral("%1 in/min").arg(perMinute, 0, 'f', 1)
                                    : QStringLiteral("%1 mm/min").arg(perMinute, 0, 'f', 0);
}

double surfaceSpeedIn(double mmPerSecond, LengthUnit unit) {
    return unit == LengthUnit::Inch ? mmPerSecond * 60.0 / kMmPerFoot : mmPerSecond * 0.06;
}

double surfaceSpeedToMmPerSecond(double value, LengthUnit unit) {
    return unit == LengthUnit::Inch ? value * kMmPerFoot / 60.0 : value / 0.06;
}

QString surfaceSpeedSuffix(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral(" ft/min") : QStringLiteral(" m/min");
}

QString lengthUnitText(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral("in") : QStringLiteral("mm");
}

QString feedUnitText(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral("in/min") : QStringLiteral("mm/min");
}

QString surfaceSpeedUnitText(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral("ft/min") : QStringLiteral("m/min");
}

QString areaUnitText(LengthUnit unit) {
    return lengthUnitText(unit) + QChar(0x00B2);
}

QString degreeText() {
    return QString(QChar(0x00B0));
}

UnitSpinBox::UnitSpinBox(Quantity quantity, const QString& unit, QWidget* parent)
    : QDoubleSpinBox(parent), quantity_(quantity), unit_(unit) {
    // A value is read when it is entered: while it is typed, "12 m" on the way to "12 mm" is a
    // value already.
    setKeyboardTracking(false);
    lineEdit()->installEventFilter(this);
    connect(lineEdit(), &QLineEdit::textEdited, this, [this] { entered_ = false; });
}

void UnitSpinBox::setUnitText(const QString& unit) {
    if (unit == unit_) {
        return;
    }
    unit_ = unit;
    // Setting the (empty) suffix shows the text again, in the new unit, and sizes the field anew.
    setSuffix(suffix());
}

TypedValue UnitSpinBox::read(const QString& text) const {
    const QLocale loc = locale();
    QString typed = text;
    // A unit fields do not convert (rpm, or none): the field's own after the number is no unit.
    if (!unit_.isEmpty() && !unitScale(quantity_, unit_.toStdString())) {
        typed = typed.trimmed();
        if (typed.endsWith(unit_, Qt::CaseInsensitive)) {
            typed.chop(unit_.size());
        }
    }
    return readTypedValue(asciiNumber(typed, loc).text, quantity_, unit_.toStdString(), decimals(),
                          asciiDecimalPoint(loc));
}

QValidator::State UnitSpinBox::validate(QString& text, int& /*pos*/) const {
    if (!specialValueText().isEmpty() && text == specialValueText()) {
        return QValidator::Acceptable;
    }
    const TypedValue typed = read(text);
    switch (typed.state) {
    case TypedState::Acceptable:
        // Out of range: refused when entered, but it may be on the way to a value in another
        // unit ("1000" before " mm" in an inch field).
        return typed.value < minimum() || typed.value > maximum() ? QValidator::Intermediate
                                                                  : QValidator::Acceptable;
    case TypedState::Intermediate:
    case TypedState::Invalid:
        break;
    }
    // Not a value: refused when it is entered, so the field keeps its value. Taking keys away as
    // they are typed would turn "12 mm/min" in a length field into 12 mm.
    return QValidator::Intermediate;
}

double UnitSpinBox::valueFromText(const QString& text) const {
    if (!specialValueText().isEmpty() && text == specialValueText()) {
        return minimum();
    }
    const TypedValue typed = read(text);
    return typed.state == TypedState::Acceptable ? typed.value : value();
}

void UnitSpinBox::setUnitShown(bool shown) {
    unitShown_ = shown;
    setSuffix(suffix()); // shown again, without it or with it
}

QString UnitSpinBox::unitSuffix() const {
    if (!unitShown_) {
        return {};
    }
    // The degree sign follows the number; other units after a space.
    return unit_ == degreeText() || unit_.isEmpty() ? unit_ : QStringLiteral(" ") + unit_;
}

QString UnitSpinBox::textFromValue(double value) const {
    QString number = QDoubleSpinBox::textFromValue(value);
    const QString point = locale().decimalPoint();
    if (!trailingZeros_ && number.contains(point)) {
        while (number.endsWith(u'0')) {
            number.chop(1);
        }
        if (number.endsWith(point)) {
            number.chop(point.size());
        }
    }
    return number + unitSuffix();
}

void UnitSpinBox::commitTyped() {
    // What is typed is in the document when this returns: Save writes it right after.
    const QPointer<UnitSpinBox> self(this);
    if (!finishFormula(true) && self) {
        interpretText();
    }
}

void UnitSpinBox::fixup(QString& input) const {
    input = input.trimmed();
}

void UnitSpinBox::enableFormulas(FieldFormula formula) {
    formulas_ = true;
    formula_ = std::move(formula);
    if (!completer_) {
        variableModel_ = new QStandardItemModel(this);
        completer_ = new QCompleter(variableModel_, this);
        completer_->setWidget(lineEdit());
        completer_->setCompletionMode(QCompleter::PopupCompletion);
        completer_->setCaseSensitivity(Qt::CaseInsensitive);
        completer_->setCompletionRole(Qt::UserRole);
        completer_->setFilterMode(Qt::MatchStartsWith);
        completer_->popup()->setObjectName(QStringLiteral("formulaVariables"));
        connect(completer_, qOverload<const QModelIndex&>(&QCompleter::activated), this,
                [this](const QModelIndex& index) {
                    insertVariable(index.data(Qt::UserRole).toString());
                });
        connect(lineEdit(), &QLineEdit::textEdited, this, [this] { completeVariable(); });
    }
    showFormulaMark();
}

void UnitSpinBox::showFormulaMark() {
    for (QAction* a : lineEdit()->actions()) {
        if (a->objectName() == QStringLiteral("formulaMark")) {
            lineEdit()->removeAction(a);
            a->deleteLater();
        }
    }
    const bool broken = !formula_.problem.isEmpty();
    lineEdit()->setStyleSheet(broken ? QStringLiteral("color: #c62828;") : QString());
    if (!hasFormula()) {
        return;
    }
    // A small italic f before the value: it is computed.
    const qreal ratio = devicePixelRatioF();
    QPixmap mark(QSize(16, 16) * ratio);
    mark.setDevicePixelRatio(ratio);
    mark.fill(Qt::transparent);
    {
        QPainter painter(&mark);
        QFont font = this->font();
        font.setItalic(true);
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(broken ? QColor(0xc6, 0x28, 0x28) : palette().color(QPalette::Highlight));
        painter.drawText(QRect(0, 0, 16, 16), Qt::AlignCenter, QStringLiteral("f"));
    }
    auto* action = new QAction(QIcon(mark), QString(), lineEdit());
    action->setObjectName(QStringLiteral("formulaMark"));
    action->setToolTip(
        broken
            ? tr("Formula: %1\nIt cannot be evaluated: %2").arg(formula_.formula, formula_.problem)
            : tr("Formula: %1").arg(formula_.formula));
    connect(action, &QAction::triggered, this, [this] { setFocus(Qt::OtherFocusReason); });
    lineEdit()->addAction(action, QLineEdit::LeadingPosition);
}

bool UnitSpinBox::finishFormula(bool now) {
    if (!formulas_) {
        return false;
    }
    if (completer_) {
        completer_->popup()->hide(); // the list of variables is done with too
    }
    QString text = lineEdit()->text().trimmed();
    // The unit shown after the number is no part of a formula ("#speed rpm" when "#speed" was
    // typed over the number alone).
    if (const QString unit = unitSuffix().trimmed();
        !unit.isEmpty() && text.endsWith(unit) && read(text).state != TypedState::Acceptable) {
        text = text.chopped(unit.size()).trimmed();
    }
    const auto later = [this, now](std::optional<std::string> value) {
        if (now) {
            // Before a save: set now, last (setting it may rebuild the page this field is on).
            if (const auto set = formula_.set) {
                set(value);
            }
            return;
        }
        // From the event loop: setting it may rebuild the page this field is on.
        QTimer::singleShot(0, this, [set = formula_.set, value = std::move(value)] {
            if (set) {
                set(value);
            }
        });
    };
    // Unchanged, or not typed in since its formula was entered and it showed the value (a field
    // of an editor that keeps the formula until OK, #345): its value again.
    if (hasFormula() && (text == formula_.formula || entered_)) {
        lineEdit()->setText(textFromValue(value()));
        return true;
    }
    if (text.isEmpty() || (!specialValueText().isEmpty() && text == specialValueText())) {
        return false;
    }
    const TypedValue typed = read(text);
    if (typed.state == TypedState::Acceptable) {
        const QPointer<UnitSpinBox> self(this);
        // A number replaces the formula. Another value than the field's is a change its owner
        // makes (and removes the formula with); the same one removes it here.
        if (hasFormula() && std::abs(typed.value - value()) < 1e-12) {
            formula_.formula.clear();
            formula_.problem.clear();
            showFormulaMark();
            later(std::nullopt);
        }
        if (self) {
            emit numberEntered(typed.value);
        }
        return false;
    }
    // Anything else is a formula: the document computes the field's value from it.
    formula_.formula = text;
    lineEdit()->setText(textFromValue(value()));
    entered_ = true;
    showFormulaMark();
    later(text.toStdString());
    return true;
}

bool UnitSpinBox::askForVariables() {
    if (!formulas_ || asking_ || !formula_.create || !formula_.variables) {
        return false;
    }
    const QString text = lineEdit()->text().trimmed();
    if (text.isEmpty() || read(text).state == TypedState::Acceptable) {
        return false;
    }
    std::vector<std::string> unknown;
    try {
        const Formula formula(text.toStdString());
        const std::vector<tooling::FormulaVariable> known = formula_.variables();
        for (const std::string& name : formula.variables()) {
            if (std::none_of(known.begin(), known.end(),
                             [&](const tooling::FormulaVariable& v) { return v.name == name; })) {
                unknown.push_back(name);
            }
        }
    } catch (const Error&) {
        return false; // not a formula: the field's error
    }
    if (unknown.empty() ||
        std::any_of(unknown.begin(), unknown.end(), [this](const std::string& name) {
            return formula_.canCreate && !formula_.canCreate(name);
        })) {
        return false;
    }
    if (completer_) {
        completer_->popup()->hide();
    }
    asking_ = true;
    askVariable(text, std::move(unknown), {});
    return true;
}

void UnitSpinBox::askVariable(const QString& formula, std::vector<std::string> names,
                              FieldFormula::NewVariables given) {
    // Its name and a value box: Submit makes it, Cancel leaves the formula to its error.
    auto* dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("newVariable"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* form = new QFormLayout(dialog);
    auto* valueBox = new QLineEdit(dialog);
    valueBox->setObjectName(QStringLiteral("newVariableValue"));
    form->addRow(QStringLiteral("#") + QString::fromStdString(names.front()), valueBox);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    QPushButton* submit = buttons->button(QDialogButtonBox::Ok);
    submit->setText(tr("Submit"));
    submit->setEnabled(false);
    form->addRow(buttons);
    connect(valueBox, &QLineEdit::textChanged, dialog, [this, submit](const QString& typed) {
        const std::string v = typed.trimmed().toStdString();
        submit->setEnabled(!v.empty() && (!formula_.readsAsValue || formula_.readsAsValue(v)));
    });
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(dialog, &QDialog::accepted, this, [this, formula, names, given, valueBox]() mutable {
        given.emplace_back(names.front(), valueBox->text().trimmed().toStdString());
        names.erase(names.begin());
        if (!names.empty()) {
            QTimer::singleShot(
                0, this,
                [this, formula, names = std::move(names), given = std::move(given)]() mutable {
                    askVariable(formula, std::move(names), std::move(given));
                });
            return;
        }
        asking_ = false;
        formula_.formula = formula;
        lineEdit()->setText(textFromValue(value()));
        entered_ = true;
        showFormulaMark();
        QTimer::singleShot(
            0, this,
            [create = formula_.create, text = formula.toStdString(), given = std::move(given)] {
                if (create) {
                    create(text, given);
                }
            });
        emit editingFinished();
    });
    connect(dialog, &QDialog::rejected, this, [this, formula] {
        // As Enter without the question: the formula is set, and its field errors.
        asking_ = false;
        lineEdit()->setText(formula);
        if (finishFormula()) {
            emit editingFinished();
        }
    });
    dialog->open();
}

void UnitSpinBox::completeVariable() {
    if (!completer_ || !formula_.variables) {
        return;
    }
    const QString text = lineEdit()->text();
    const int cursor = lineEdit()->cursorPosition();
    int start = cursor;
    while (start > 0 && (text.at(start - 1).isLetterOrNumber() || text.at(start - 1) == u'_')) {
        --start;
    }
    if (start == 0 || text.at(start - 1) != u'#') {
        completer_->popup()->hide();
        return;
    }
    variableModel_->clear();
    for (const tooling::FormulaVariable& v : formula_.variables()) {
        const QString name = QStringLiteral("#") + QString::fromStdString(v.name);
        QString shown;
        if (v.value) {
            const QString unit =
                QString::fromStdString(tooling::quantityUnit(v.quantity, formula_.unit));
            const QString number = QString::number(*v.value, 'g', 7);
            shown = QStringLiteral("%1  = %2%3")
                        .arg(name, number,
                             unit.isEmpty() || unit == degreeText() ? unit
                                                                    : QStringLiteral(" ") + unit);
        } else {
            shown = tr("%1  (no value: %2)").arg(name, QString::fromStdString(v.missing));
        }
        auto* item = new QStandardItem(shown);
        item->setData(name, Qt::UserRole);
        item->setToolTip(QString::fromStdString(v.description));
        variableModel_->appendRow(item);
    }
    completer_->setCompletionPrefix(text.mid(start - 1, cursor - start + 1));
    if (completer_->completionCount() == 0) {
        completer_->popup()->hide();
        return;
    }
    // Under the cursor (QLineEdit::cursorRect is protected: the input method has it too).
    QRect rect = lineEdit()->inputMethodQuery(Qt::ImCursorRectangle).toRect();
    rect.setWidth(completer_->popup()->sizeHintForColumn(0) +
                  completer_->popup()->verticalScrollBar()->sizeHint().width());
    completer_->complete(rect);
}

void UnitSpinBox::insertVariable(const QString& name) {
    QString text = lineEdit()->text();
    const int cursor = lineEdit()->cursorPosition();
    int start = cursor;
    while (start > 0 && (text.at(start - 1).isLetterOrNumber() || text.at(start - 1) == u'_')) {
        --start;
    }
    if (start > 0 && text.at(start - 1) == u'#') {
        --start;
    }
    text.replace(start, cursor - start, name);
    lineEdit()->setText(text);
    lineEdit()->setCursorPosition(start + static_cast<int>(name.size()));
}

void UnitSpinBox::focusOutEvent(QFocusEvent* event) {
    if (formulas_ && (asking_ || event->reason() == Qt::PopupFocusReason ||
                      (completer_ && completer_->popup()->isVisible()))) {
        // To the list of variables (or a menu): still editing. The base class would read the
        // formula being typed as a value and put the value back.
        QWidget::focusOutEvent(event);
        return;
    }
    (void)finishFormula();
    QDoubleSpinBox::focusOutEvent(event);
}

void UnitSpinBox::keyPressEvent(QKeyEvent* event) {
    if (formulas_ && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        askForVariables()) {
        event->accept(); // the editing is done once the new variables are asked for
        return;
    }
    if (formulas_ && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        finishFormula()) {
        event->accept();
        emit editingFinished();
        return;
    }
    QDoubleSpinBox::keyPressEvent(event);
}

void UnitSpinBox::focusInEvent(QFocusEvent* event) {
    QDoubleSpinBox::focusInEvent(event);
    if (formulas_ && (asking_ || event->reason() == Qt::PopupFocusReason)) {
        return; // back from the list of variables: the text being typed stays
    }
    if (hasFormula()) {
        // Its formula to edit, once the focus has settled (a click places the cursor after this).
        selectOnRelease_ = false;
        QTimer::singleShot(0, this, [this] {
            if (hasFocus() && hasFormula()) {
                lineEdit()->setText(formula_.formula);
                lineEdit()->selectAll();
            }
        });
        return;
    }
    switch (event->reason()) {
    case Qt::TabFocusReason:
    case Qt::BacktabFocusReason:
    case Qt::ShortcutFocusReason:
        selectNumber();
        break;
    case Qt::MouseFocusReason:
        // The click places the cursor after this: select when it is done, unless it dragged a
        // selection of its own.
        selectOnRelease_ = true;
        break;
    default:
        break;
    }
}

bool UnitSpinBox::eventFilter(QObject* watched, QEvent* event) {
    if (watched == lineEdit() && event->type() == QEvent::MouseButtonDblClick) {
        // All of it, unit included, not the word under the pointer.
        selectOnRelease_ = false;
        lineEdit()->selectAll();
        return true;
    }
    if (watched == lineEdit() && event->type() == QEvent::MouseButtonRelease && selectOnRelease_ &&
        !hasFormula()) {
        selectOnRelease_ = false;
        // After the line edit has had the release.
        QTimer::singleShot(0, this, [this] {
            if (hasFocus() && !lineEdit()->hasSelectedText()) {
                selectNumber();
            }
        });
    }
    if (watched == lineEdit() && event->type() == QEvent::FocusOut) {
        selectOnRelease_ = false;
    }
    if (watched == lineEdit() && event->type() == QEvent::ToolTip && hasFormula()) {
        QString tip = toolTip();
        tip += (tip.isEmpty() ? QString() : QStringLiteral("\n\n")) +
               tr("Formula: %1").arg(formula_.formula);
        if (!formula_.problem.isEmpty()) {
            tip += QStringLiteral("\n") + tr("It cannot be evaluated: %1").arg(formula_.problem);
        }
        QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(), tip, this);
        return true;
    }
    return QDoubleSpinBox::eventFilter(watched, event);
}

void UnitSpinBox::selectNumber() {
    QLineEdit* edit = lineEdit();
    const QString text = edit->text();
    if (!specialValueText().isEmpty() && text == specialValueText()) {
        edit->selectAll();
        return;
    }
    const QLocale loc = locale();
    const AsciiNumber ascii = asciiNumber(text, loc);
    const std::size_t bytes = numberLength(ascii.text, asciiDecimalPoint(loc));
    const int length = ascii.from[bytes];
    edit->setSelection(0, length);
}

LengthSpinBox::LengthSpinBox(double mm, LengthUnit unit, double minMm, double maxMm,
                             QWidget* parent)
    : UnitSpinBox(Quantity::Length, lengthUnitText(unit), parent), factor_(factor(unit)),
      minMm_(minMm), maxMm_(maxMm) {
    setDecimals(lengthDecimals(unit) + 1);
    setRange(minMm / factor_, maxMm / factor_);
    setSingleStep(unit == LengthUnit::Inch ? 0.01 : 0.1);
    setValue(mm / factor_);
    connect(this, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { emit mmChanged(v * factor_); });
}

void LengthSpinBox::setUnit(LengthUnit unit) {
    const double length = mm();
    const QSignalBlocker block(this);
    factor_ = factor(unit);
    setDecimals(lengthDecimals(unit) + 1);
    setRange(minMm_ / factor_, maxMm_ / factor_);
    setSingleStep(unit == LengthUnit::Inch ? 0.01 : 0.1);
    setUnitText(lengthUnitText(unit));
    setValue(length / factor_);
}

} // namespace ocam::gui
