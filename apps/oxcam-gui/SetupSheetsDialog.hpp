// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Setup Sheets (ADR-0012): the built-in generators and the user's, as Libraries >
// Posts lists posts (#262): copy one into the user's folder, edit it in the external editor,
// delete it to the trash, open the folder.

#pragma once

#include "SetupSheetLibrary.hpp"

#include <QDialog>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

class QPushButton;
class QTextBrowser;
class QTreeWidget;

namespace ocam::gui {

namespace test {
class SetupSheetsDialogProbe;
}

class SetupSheetsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SetupSheetsDialog(QWidget* parent = nullptr);

private:
    friend class test::SetupSheetsDialogProbe;

    struct Row {
        std::optional<post::SheetGenerator> generator;
        std::filesystem::path file; ///< Empty for built-in generators.
        std::string source;         ///< The file's bytes when listed (a user file).
        std::string error;
    };

    void reload(const std::filesystem::path& select = {});
    void showSelected();
    const Row* selected() const;
    void copySelected();
    void deleteSelected();
    void editSelected();

    std::vector<Row> rows_;
    QTreeWidget* list_ = nullptr;
    QTextBrowser* details_ = nullptr;
    QPushButton* edit_ = nullptr;
    QPushButton* copy_ = nullptr;
    QPushButton* delete_ = nullptr;
};

} // namespace ocam::gui
