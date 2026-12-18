// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A G-code insert's page in the Properties panel (issue #247, DL-0122).

#include "ParamEditors.hpp"
#include "PropertyPanel.hpp"
#include "SnippetLibrary.hpp"
#include "SnippetLibraryDialog.hpp"
#include "Translations.hpp"
#include "Units.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Snippets.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>

#include <QAbstractItemDelegate>
#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <functional>
#include <optional>
#include <string>

namespace ocam::gui {
namespace {

using document::Project;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}
std::string ss(const QString& s) {
    return s.toStdString();
}

/// Calls `left` when the widget loses the focus: a multi-line text is kept when it is left, not
/// at each key.
class FocusOutWatch : public QObject {
public:
    FocusOutWatch(QWidget* widget, std::function<void()> left)
        : QObject(widget), left_(std::move(left)) {
        widget->installEventFilter(this);
    }
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() == QEvent::FocusOut) {
            left_();
        }
        return false;
    }

private:
    std::function<void()> left_;
};

} // namespace

void PropertyPanel::commitTyping() {
    // A cell being typed in a list (the project's variables) keeps its text as leaving it does:
    // its editor is on the list's viewport.
    QWidget* focus = QApplication::focusWidget();
    // A field of a value (a project variable's, in the list's cell) takes it as leaving it does.
    for (QWidget* w = focus; w && isAncestorOf(w); w = w->parentWidget()) {
        if (auto* field = qobject_cast<UnitSpinBox*>(w)) {
            field->commitTyped();
            return;
        }
    }
    QWidget* viewport = focus ? focus->parentWidget() : nullptr;
    if (auto* view =
            qobject_cast<QAbstractItemView*>(viewport ? viewport->parentWidget() : nullptr);
        view && view->viewport() == viewport && isAncestorOf(view)) {
        if (QAbstractItemDelegate* d = view->itemDelegateForIndex(view->currentIndex())) {
            emit d->commitData(focus);
        }
        return;
    }
    // A line edit keeps its text at editingFinished: Return, or leaving it.
    if (auto* line = qobject_cast<QLineEdit*>(QApplication::focusWidget());
        line && isAncestorOf(line) && line->isModified()) {
        line->setModified(false);
        emit line->editingFinished();
    }
    if (commitInsertText_) {
        commitInsertText_();
    }
}

void PropertyPanel::buildInsert(QFormLayout* form, const document::Operation& op) {
    // A G-code insert (issue #247, DL-0122): what it puts into the program, written as shown.
    const Project& p = doc_->project();
    const Uuid id = op.id;
    auto edit = [this, id](const std::string& label,
                           std::function<void(document::Operation&)> change) {
        commit(label, [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                change(*o);
            }
        });
    };
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    if (!info) {
        return;
    }
    const auto textOf = [&](const char* key) {
        return op.parameters.contains(key) && op.parameters.at(key).is_string()
                   ? op.parameters.at(key).get<std::string>()
                   : std::string();
    };
    // Kind and, for a dwell, its time: the strategy's parameters.
    for (const strategies::ParamDef& def : info->params) {
        if (!info->applies(def, op.parameters)) {
            continue;
        }
        const std::string key = def.key;
        const Json* current = op.parameters.contains(key) ? &op.parameters.at(key) : nullptr;
        QWidget* editor = createParamEditor(
            def, current, unit_,
            [edit, key](const Json& v) {
                edit("Change " + key, [&](document::Operation& o) { o.parameters[key] = v; });
            },
            nullptr, nullptr);
        editor->setObjectName(QStringLiteral("param_") + QString::fromStdString(key));
        form->addRow(trStrategy(def.label), editor);
    }
    const std::optional<document::InsertKind> kind =
        document::parseInsertKind(strategies::ParamReader(*info, op.parameters).choice("kind"));
    if (!kind) {
        return;
    }
    const auto note = [form](const QString& text) {
        auto* label = new QLabel(text);
        label->setWordWrap(true);
        label->setStyleSheet(QStringLiteral("color: palette(placeholder-text);"));
        form->addRow(QString(), label);
        return label;
    };
    const auto monospace = [](QPlainTextEdit* e) {
        e->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        e->setLineWrapMode(QPlainTextEdit::NoWrap);
        e->setMinimumHeight(110);
    };

    switch (*kind) {
    case document::InsertKind::OptionalStop:
    case document::InsertKind::Stop:
    case document::InsertKind::Comment: {
        auto* message = new QLineEdit(qs(textOf("message")));
        message->setObjectName(QStringLiteral("insertMessage"));
        message->setToolTip(*kind == document::InsertKind::Comment
                                ? tr("The comment, written in parentheses on its own line")
                                : tr("A comment written before the stop: what the operator is to "
                                     "do (optional)"));
        connect(message, &QLineEdit::editingFinished, this, [edit, message] {
            edit("Change insert message",
                 [&](document::Operation& o) { o.parameters["message"] = ss(message->text()); });
        });
        form->addRow(*kind == document::InsertKind::Comment ? tr("Comment") : tr("Message"),
                     message);
        note(*kind == document::InsertKind::Comment
                 ? tr("The post writes it as its comments, (TEXT) on most controls.")
                 : tr("Counts as 0 s in the cycle time: the machine waits for the operator. "
                      "Coolant and the spindle are turned on again after it."));
        break;
    }
    case document::InsertKind::Dwell:
        note(tr("Its time is in the cycle time."));
        break;
    case document::InsertKind::Raw: {
        auto* text = new QPlainTextEdit(qs(textOf("text")));
        text->setObjectName(QStringLiteral("insertText"));
        monospace(text);
        text->setToolTip(tr("Written to the program exactly as it is here, one block per line "
                            "(numbered if the program numbers its blocks)"));
        // Kept when the field is left (each key is not an edit of its own), and before a save.
        const QPointer<QPlainTextEdit> field(text);
        const std::string shown = textOf("text");
        const auto keep = [edit, field, shown] {
            if (!field || ss(field->toPlainText()) == shown) {
                return;
            }
            const std::string now = ss(field->toPlainText());
            edit("Change G-code", [&](document::Operation& o) {
                if (!o.parameters.contains("text") || o.parameters.at("text") != now) {
                    o.parameters["text"] = now;
                }
            });
        };
        new FocusOutWatch(text, keep);
        commitInsertText_ = keep;
        form->addRow(tr("G-code"), text);
        note(tr("Counts as 0 s in the cycle time, and the simulation and collision checks pass "
                "over it. After it the program does not know where the machine is: it goes to "
                "the safe Z first, and states the spindle, coolant and tool length again."));
        break;
    }
    case document::InsertKind::Snippet: {
        const std::string snippetId = textOf("snippet");
        const document::Snippet* snippet = p.findSnippet(snippetId);
        auto* choose = new QComboBox;
        choose->setObjectName(QStringLiteral("insertSnippet"));
        if (!snippet) {
            choose->addItem(tr("(choose a snippet)"), QString());
        }
        for (const document::Snippet& sn : p.snippets) {
            choose->addItem(qs(sn.name), qs(sn.id));
            if (sn.id == snippetId) {
                choose->setCurrentIndex(choose->count() - 1);
            }
        }
        choose->insertSeparator(choose->count());
        choose->addItem(tr("From the library…"), QStringLiteral("library:"));
        choose->setToolTip(tr("The project's snippets; From the library… copies one from your "
                              "snippet library into the project"));
        const int shown = choose->currentIndex();
        connect(choose, &QComboBox::activated, this, [this, id, choose, shown, edit](int) {
            const QString picked = choose->currentData().toString();
            if (picked == QStringLiteral("library:")) {
                {
                    const QSignalBlocker block(choose);
                    choose->setCurrentIndex(shown);
                }
                SnippetLibraryDialog dialog(SnippetLibraryDialog::Mode::Choose, this);
                if (dialog.exec() != QDialog::Accepted || !dialog.chosen()) {
                    return;
                }
                const document::Snippet chosen = *dialog.chosen();
                commit("Use snippet " + chosen.name, [&](Project& pr) {
                    if (!pr.findSnippet(chosen.id)) {
                        pr.snippets.push_back(chosen);
                    }
                    if (document::Operation* o = pr.findOperation(id)) {
                        o->parameters["snippet"] = chosen.id;
                    }
                });
                return;
            }
            if (picked.isEmpty()) {
                return;
            }
            edit("Use snippet",
                 [&](document::Operation& o) { o.parameters["snippet"] = ss(picked); });
        });
        form->addRow(tr("Snippet"), choose);
        if (!snippet) {
            break;
        }
        if (!snippet->description.empty()) {
            note(qs(snippet->description));
        }
        if (snippet->machineSpecific) {
            auto* warn = note(tr("For one machine or control: check its codes against your "
                                 "machine's manual."));
            warn->setStyleSheet(QStringLiteral("color: rgb(200, 120, 20);"));
        }
        // The library's copy, when it was changed there after the project took its own.
        if (const std::optional<document::Snippet> library = SnippetLibrary::find(snippet->id);
            library && document::libraryIsNewer(*library, *snippet)) {
            auto* update = new QPushButton(tr("Update From Library"));
            update->setObjectName(QStringLiteral("insertUpdateSnippet"));
            update->setToolTip(tr("The snippet library has a newer '%1' (saved %2): use it in "
                                  "this project, for every insert that uses it")
                                   .arg(qs(library->name), qs(library->modified)));
            const document::Snippet newer = *library;
            connect(update, &QPushButton::clicked, this, [this, newer] {
                commit("Update snippet " + newer.name, [&](Project& pr) {
                    for (document::Snippet& sn : pr.snippets) {
                        if (sn.id == newer.id) {
                            sn = newer;
                        }
                    }
                });
            });
            form->addRow(QString(), update);
        }
        const Json values =
            op.parameters.contains("values") && op.parameters.at("values").is_object()
                ? op.parameters.at("values")
                : Json::object();
        for (const document::SnippetParameter& param : snippet->parameters) {
            const std::string key = param.key;
            auto* field = new QLineEdit(values.contains(key) && values.at(key).is_string()
                                            ? qs(values.at(key).get<std::string>())
                                            : QString());
            field->setObjectName(QStringLiteral("insertValue_") + qs(key));
            field->setPlaceholderText(qs(param.defaultValue));
            field->setToolTip(param.number ? tr("A number; empty: the snippet's default")
                                           : tr("Written as typed; empty: the snippet's default"));
            connect(field, &QLineEdit::editingFinished, this, [edit, field, key] {
                const std::string v = ss(field->text().trimmed());
                edit("Change " + key, [&](document::Operation& o) {
                    Json& vs = o.parameters["values"];
                    if (!vs.is_object()) {
                        vs = Json::object();
                    }
                    if (v.empty()) {
                        vs.erase(key);
                    } else {
                        vs[key] = v;
                    }
                });
            });
            form->addRow(qs(param.label.empty() ? param.key : param.label), field);
        }
        // What it writes, exactly.
        auto* output = new QPlainTextEdit;
        output->setObjectName(QStringLiteral("insertOutput"));
        output->setReadOnly(true);
        monospace(output);
        try {
            output->setPlainText(qs(document::fillSnippet(*snippet, values)));
        } catch (const Error& e) {
            output->setPlainText(qs(e.what()));
        }
        output->setToolTip(tr("What the insert writes to the program, as it is here"));
        form->addRow(tr("Output"), output);
        note(tr("Counts as 0 s in the cycle time, and the simulation and collision checks pass "
                "over it. After it the program does not know where the machine is: it goes to "
                "the safe Z first, and states the spindle, coolant and tool length again."));
        break;
    }
    }
}

} // namespace ocam::gui
