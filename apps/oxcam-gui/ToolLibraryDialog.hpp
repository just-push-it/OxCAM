// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tool library manager. Edits a copy of a ToolLibrary: either a library file (*.ocamtools), with
// open/save and "copy to project", or the tool snapshot of the open project. Tools and holders
// have a tab each; holders are made from dimensions, edited point by point or imported from a
// STEP model. The tool list shows the tools by number, then name, as a machine's tool table does
// (a click on a column header sorts by that column; the library keeps its own order). It filters by
// type or family, diameter and text (the type and diameter filters are kept per user); a tool's
// holder is picked among holders of its kind (a project tool's also from the user's libraries:
// "From library…"), and its stickout and the assembly's gauge length are edited together. A
// tool's cutting presets are edited in their own window (CuttingPresetDialog). A library file's
// name is edited at the top; closing with unsaved changes asks first. A library
// file's tools are organized in folders, shown beside the list (a click shows a folder's tools),
// and may have no tool number, or share one: they get theirs in the project (DL-0110). Import
// adds the tools of tool libraries exported from Autodesk Fusion as JSON, each file's in a folder.

#pragma once

#include <ocam/tooling/FusionImport.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <QDialog>
#include <QMap>
#include <QPointer>
#include <QStringList>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QDoubleSpinBox;
class QFormLayout;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTabWidget;
class QTableWidget;
class QMenu;
class QTreeWidget;

namespace ocam::gui {

class FoldSection;
class LengthSpinBox;
class UnitSpinBox;
class ToolProfileView;

namespace test {
class ToolLibraryDialogProbe;
}

class ToolLibraryDialog : public QDialog {
    Q_OBJECT
    friend class test::ToolLibraryDialogProbe;

public:
    enum class Mode { LibraryFile, ProjectTools };

    ToolLibraryDialog(tooling::ToolLibrary library, Mode mode, QWidget* parent = nullptr);
    ~ToolLibraryDialog() override;

    const tooling::ToolLibrary& library() const noexcept { return lib_; }

    /// LibraryFile mode: the file being edited (if any).
    void setFile(const std::optional<std::filesystem::path>& file);
    const std::optional<std::filesystem::path>& file() const noexcept { return file_; }

    /// LibraryFile mode: shows Copy to Project on the Tools tab, where the handler receives the
    /// selected tools and the holders they reference, and on the Holders tab, where it receives
    /// no tool and the selected holders.
    using AddToProjectHandler =
        std::function<void(const std::vector<tooling::Tool>&, const std::vector<tooling::Holder>&)>;
    void setAddToProjectHandler(AddToProjectHandler handler);
    /// The selected tools the filters show, and the holders they reference.
    std::pair<std::vector<tooling::Tool>, std::vector<tooling::Holder>> selectedTools() const;
    /// The holders selected in the Holders tab.
    std::vector<tooling::Holder> selectedHolders() const;

    /// The user's tool libraries, for their holders (see setLibraryHolders()).
    using LibrarySource = std::function<std::vector<tooling::ToolLibrary>()>;
    /// ProjectTools mode: a tool's Holder box ends with "From library…", which chooses among
    /// the holders of these libraries that fit the tool and are not the project's yet. The
    /// holder chosen is copied into the library edited here and the tool takes it.
    void setLibraryHolders(LibrarySource source);
    /// Copies `holder` into the library (unless one of its id is there) and gives it to the
    /// current tool, as choosing it from a library does.
    void useLibraryHolder(const tooling::Holder& holder);
    /// The id of the preset highlighted in the current tool's Cutting presets list; none when
    /// no preset is highlighted.
    std::optional<Uuid> selectedPreset() const;
    /// Highlights the current tool's preset with this id; without one, nothing changes.
    void selectPreset(const Uuid& id);

    /// Shows the editor as a part of another window (the tool libraries window): no window
    /// frame, no Open, Import or OK/Cancel/Close buttons, and Escape goes to the window. With
    /// `footer`, the window's row of buttons, the line that says how the library stands goes at
    /// the start of that row. With `foldersHosted` the window shows the library's folders itself
    /// (under the library, in its list): the folder list beside the tools stays hidden, and
    /// foldersChanged() and currentFolderChanged() say when the window's copy is out of date.
    void setEmbedded(QBoxLayout* footer = nullptr, bool foldersHosted = false);
    /// Takes a library name being typed, then, for a library file with unsaved changes, asks to
    /// save them (Save, Discard or Cancel). False when cancelled.
    bool finishEditing();

    /// Adds a tool of `type` sized for the preferred unit (10 mm or 1/2 in) and selects it.
    void addTool(tooling::ToolType type);
    void addSolidBoringBar();
    /// Adds a holder (a generic stepped one) and shows it in the holders tab.
    void addHolder();
    /// Adds an ISO turning holder, a square shank or a boring bar, and shows it in the holders tab.
    void addTurningHolder(bool boringBar);
    void addTurningStick(bool bar);
    /// Adds a holder made from a STEP model, after the import dialog; false when cancelled or
    /// the file cannot be read.
    bool importHolder(const QString& path);
    /// Sets the tool list's filters.
    void setToolFilter(const tooling::ToolFilter& filter);
    /// The filters the tool list shows.
    tooling::ToolFilter toolFilter() const;
    /// Opens the cutting preset editor for the current tool at preset `index`; true when its
    /// changes were kept.
    bool editPresets(int index);

    /// LibraryFile mode: true when the library differs from the file.
    bool isModified() const;

    /// What importTools() did, for the user to read.
    struct ImportSummary {
        int tools = 0;      ///< Tools added.
        int holders = 0;    ///< Holders added.
        int present = 0;    ///< Tools the library had already: left as they are.
        QStringList notes;  ///< What was left out or changed, "<file>: <note>".
        QStringList failed; ///< The files that could not be read, with the reason.
        int files = 0;      ///< The files asked for.
        /// One of `notes` in its parts.
        struct Detail {
            QString file; ///< The file's name without its extension.
            tooling::ImportNote note;
        };
        std::vector<Detail> details; ///< The notes in the order of `notes`.
    };
    /// LibraryFile mode: adds the tools of tool libraries exported from Autodesk Fusion as JSON
    /// (tooling::importFusionTools), each file's in a folder of the file's name.
    ImportSummary importTools(const QStringList& paths);
    /// LibraryFile mode: importTools(), then the import report (ImportReportDialog), which stays
    /// open beside this window until it is closed or the next import.
    void importAndReport(const QStringList& paths);
    /// Shows the tool with this id: its folder, its row (also when the filters hide it) and its
    /// editor. False when the library has no such tool.
    bool showTool(const Uuid& id);
    /// LibraryFile mode: the folder whose tools the list shows; empty for all tools.
    QString currentFolder() const;
    void setCurrentFolder(const QString& path);
    /// LibraryFile mode: adds the folder `path` (names joined by '/') and shows it.
    void addFolder(const QString& path);
    /// LibraryFile mode: moves the selected tools into the folder `path`; empty for no folder.
    void moveSelectedTo(const QString& path);
    /// LibraryFile mode: fills `menu` with what is done to the folder shown and with the selected
    /// tools' move into a folder.
    void fillFolderMenu(QMenu* menu);

signals:
    /// LibraryFile mode: the library's folders, or the count of tools in one, changed.
    void foldersChanged();
    /// LibraryFile mode: another folder's tools are shown.
    void currentFolderChanged();

public slots:
    /// LibraryFile mode: asks to save unsaved changes first (Save, Discard or Cancel).
    void reject() override;

protected:
    /// Enter only commits the field it is pressed in: it presses no button (Qt would press the
    /// first one, Duplicate, or OK).
    void keyPressEvent(QKeyEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    /// A section of an editor and the form of labelled fields in it.
    struct FormSection {
        FoldSection* section = nullptr;
        QFormLayout* form = nullptr;
    };

    void buildUi();
    /// Shows or hides the row of `field` in the tool editor.
    void setRowVisible(QWidget* field, bool on);
    /// The label of `field`'s row in the tool editor.
    QLabel* rowLabel(QWidget* field) const;
    /// Lines up the fields of `parts` in one column; with `hideEmpty`, a section none of whose
    /// rows shows is hidden.
    static void tidySections(const std::vector<FormSection>& parts, bool hideEmpty);
    /// Makes Tab go through `parts` from top to bottom.
    static void chainTabOrder(const std::vector<FormSection>& parts);
    void rebuildTable();
    /// Orders `rows_` by the sort column (tool number by default), then number, then name.
    void sortRows();
    /// Writes the tool shown on display row `row` into the table.
    void fillRow(int row);
    /// The display row of tool `index` in `lib_.tools`; -1 when there is none.
    int rowOfTool(int index) const;
    /// Makes tool `index` (in `lib_.tools`) the current one and selects its row; -1 for none.
    void selectTool(int index);
    /// Scrolls the tool list to the current tool.
    void scrollToCurrentTool();
    void loadEditor();
    void commitEditor();
    void loadPresets();
    void updateTitle();
    /// LibraryFile mode: with unsaved changes, asks to save them. False when cancelled.
    bool maybeSave();
    void updateFieldVisibility();
    void applyUnitSuffixes(LengthUnit unit);
    void refreshCurrentRow();
    void updateIssues();
    void duplicateTool();
    void deleteTools();
    /// Hides the tools the filters leave out. `keepCurrent` keeps the current tool shown;
    /// otherwise a hidden current tool gives way to the first one shown.
    void applyFilter(bool keepCurrent);
    /// The tools (indexes in `lib_.tools`, ascending) of the selected rows the filters show.
    std::vector<int> selectedToolIndices() const;
    /// Shows the assembly's gauge length (rotating tools only).
    void updateGauge();
    /// The gauge length was edited: the stickout follows.
    void commitGauge();
    void openFile();
    bool saveFile(bool askForPath);
    /// The library's problems: a library file's tools need no number of their own.
    std::vector<std::string> issues() const;
    /// Fills the folder list from the library, keeping the folder shown; hidden while the library
    /// has no folder.
    void rebuildFolders();
    void newFolder();
    void renameFolder();
    void deleteFolder();
    /// Asks for exported libraries, imports them and says what happened.
    void importFromFiles();
    tooling::Tool* currentTool();

    // Holders.
    QWidget* buildHolderList();
    /// Hides the holders the search field leaves out. `keepCurrent` keeps the current holder
    /// shown; otherwise a hidden current holder gives way to the first one shown.
    void applyHolderFilter(bool keepCurrent);
    /// The holders (indexes in `lib_.holders`, ascending) of the selected rows the search shows.
    std::vector<int> selectedHolderIndices() const;
    QWidget* buildHolderEditor();
    void showHolders(bool on);
    void buildIsoHolderBox();
    void buildStickHolderBox(QFormLayout* form);
    void commitStickHolder();
    void loadIsoHolder(const tooling::TurningHolderCode& code);
    void commitIsoHolder();
    void commitIsoDesignation();
    /// Sets the current holder's code, keeps the tools in it fitted, and shows the result.
    void applyIsoHolder(const tooling::TurningHolderCode& code);
    void rebuildHolderTable();
    void refreshHolderRow();
    void refreshHolderCombo();
    /// The holders of the user's libraries that fit `tool` and the library has not, each once:
    /// with the name of the library it is taken from.
    std::vector<std::pair<tooling::Holder, QString>>
    libraryHoldersFor(const tooling::Tool& tool) const;
    /// "From library…": asks for one of libraryHoldersFor() the current tool and uses it.
    void chooseLibraryHolder();
    /// Why `holder` does not take `tool`, in a sentence.
    QString holderMismatchText(const tooling::Tool& tool, const tooling::Holder& holder) const;
    void selectHolder(int row);
    void loadHolderEditor();
    void commitHolderEditor();
    void commitHolderPoints();
    /// Sets the current holder's gauge line at `mm` above its tool face; unset at the top of its
    /// outline.
    void setHolderGauge(std::optional<double> mm);
    /// Highlights the outline rows selected in the table in the preview.
    void highlightOutlineRows();
    void duplicateHolder();
    void deleteHolders();
    void holderFromDimensions();
    tooling::Holder* currentHolder();

    tooling::ToolLibrary lib_;
    Mode mode_;
    int current_ = -1; ///< The current tool's index in `lib_.tools`.
    /// Display order: the index in `lib_.tools` of the tool on each table row.
    std::vector<int> rows_;
    int sortColumn_ = 0;
    Qt::SortOrder sortOrder_ = Qt::AscendingOrder;
    bool loading_ = false;
    std::optional<std::filesystem::path> file_;
    tooling::ToolLibrary saved_; ///< LibraryFile mode: the library as the file holds it.
    AddToProjectHandler addToProject_;
    LibrarySource libraries_; ///< ProjectTools mode: where "From library…" finds holders.

    QTableWidget* table_ = nullptr;
    QTreeWidget* folders_ = nullptr;     ///< LibraryFile mode: the library's folders.
    QWidget* toolEditor_ = nullptr;      ///< The selected tool's fields.
    std::vector<FormSection> toolForms_; ///< Its sections, top to bottom.
    FoldSection* holderSection_ = nullptr;
    QLabel* modified_ = nullptr; ///< LibraryFile mode: says the library has unsaved changes.
    QSpinBox* number_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* type_ = nullptr;
    QLineEdit* material_ = nullptr;
    QLineEdit* coating_ = nullptr;
    QLineEdit* vendor_ = nullptr;
    QLineEdit* partNumber_ = nullptr;
    QLineEdit* productUrl_ = nullptr;
    QLineEdit* insertPartNumber_ = nullptr;
    QLineEdit* insertUrl_ = nullptr;
    QLineEdit* comment_ = nullptr;
    QComboBox* holder_ = nullptr;
    QLabel* holderNote_ = nullptr;
    QLabel* widest_ = nullptr; ///< A face mill's widest diameter, which follows from its edge.
    QComboBox* locking_ = nullptr;
    UnitSpinBox* stickout_ = nullptr;
    UnitSpinBox* gauge_ = nullptr;
    QCheckBox* live_ = nullptr;
    QLineEdit* filterText_ = nullptr;
    QComboBox* filterType_ = nullptr;
    LengthSpinBox* filterMin_ = nullptr;
    LengthSpinBox* filterMax_ = nullptr;
    QLabel* filterCount_ = nullptr;
    QSpinBox* flutes_ = nullptr;
    QComboBox* threadHand_ = nullptr;
    QComboBox* threadForm_ = nullptr; ///< A thread mill's: multi-form or single point.
    QSpinBox* orientation_ = nullptr;
    QComboBox* hand_ = nullptr;
    QComboBox* unit_ = nullptr;
    QComboBox* insertShape_ = nullptr;
    QMap<QString, UnitSpinBox*> lengths_; ///< keyed by field id
    QLineEdit* libraryName_ = nullptr;
    QListWidget* presets_ = nullptr;
    QPushButton* editPresets_ = nullptr;
    ToolProfileView* preview_ = nullptr;
    QPointer<QLabel> issues_;
    bool statusHosted_ = false; ///< `issues_` is in the footer of the window this is part of.
    QPushButton* copyToProject_ = nullptr;
    QPushButton* copyHoldersToProject_ = nullptr; ///< The Holders tab's Copy to Project.
    QPushButton* openButton_ = nullptr;
    QPushButton* importButton_ = nullptr;
    QDialogButtonBox* buttonBox_ = nullptr;
    bool embedded_ = false;
    bool foldersHosted_ = false;     ///< The window this is part of shows the folders.
    QPointer<QDialog> importReport_; ///< The last import's report, while it is open.
    FoldSection* presetsBox_ = nullptr;
    QTabWidget* lists_ = nullptr;
    QStackedWidget* editors_ = nullptr;

    int currentHolder_ = -1;
    bool loadingHolder_ = false;
    QTableWidget* holderTable_ = nullptr;
    QLineEdit* holderFilterText_ = nullptr;
    QWidget* holderEditor_ = nullptr;
    QLineEdit* holderName_ = nullptr;
    QComboBox* holderKind_ = nullptr;
    QComboBox* holderUnit_ = nullptr;
    QLineEdit* holderVendor_ = nullptr;
    QLineEdit* holderPartNumber_ = nullptr;
    QLineEdit* holderComment_ = nullptr;
    QTableWidget* holderPoints_ = nullptr;
    LengthSpinBox* holderGauge_ = nullptr;
    QPushButton* holderGaugeAtPoint_ = nullptr;
    QWidget* holderGaugeRow_ = nullptr;
    QLabel* holderInfo_ = nullptr;
    QFormLayout* holderForm_ = nullptr;
    std::vector<FormSection> holderForms_; ///< The holder editor's sections with a form.
    FoldSection* holderOutline_ = nullptr;
    // ISO turning holders: the designation, letter by letter.
    FoldSection* isoBox_ = nullptr;
    FoldSection* stickBox_ = nullptr;
    QComboBox* stickType_ = nullptr;
    UnitSpinBox* stickWidth_ = nullptr;
    UnitSpinBox* stickF_ = nullptr;
    UnitSpinBox* stickLength_ = nullptr;
    QFormLayout* isoForm_ = nullptr;
    QLineEdit* isoDesignation_ = nullptr;
    QComboBox* isoType_ = nullptr;
    QComboBox* isoBarType_ = nullptr;
    QComboBox* isoClamping_ = nullptr;
    QComboBox* isoShape_ = nullptr;
    QComboBox* isoStyle_ = nullptr;
    UnitSpinBox* isoStyleAngle_ = nullptr;
    QComboBox* isoClearance_ = nullptr;
    UnitSpinBox* isoClearanceAngle_ = nullptr;
    UnitSpinBox* isoLengthValue_ = nullptr;
    QComboBox* isoHand_ = nullptr;
    UnitSpinBox* isoHeight_ = nullptr;
    UnitSpinBox* isoWidth_ = nullptr;
    QComboBox* isoLength_ = nullptr;
    QSpinBox* isoSize_ = nullptr;
    UnitSpinBox* isoF_ = nullptr;
};

} // namespace ocam::gui
