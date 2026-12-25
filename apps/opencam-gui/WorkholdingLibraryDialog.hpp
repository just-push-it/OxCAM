// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Workholding editor (DL-0035), along the lines of the machine editor: the user's templates
// (WorkholdingLibrary) on the left; for the selected one, a 3D preview of its STEP parts and the
// parts table (rename, merge, hide, isolate, carried by the base or a member), the moving
// members (linear, with limits, optionally linked), the datums (picked on faces, edges and
// vertices in the preview, typed, offset or midway), and the stock holdings (jaws, dovetail,
// seat), with the mount datum the workholding sits on the machine by.
//
// A workholding has a kind (WorkholdingTemplate::type), and the editor shows the settings that
// kind has: what holds the stock (each a datum, picked in the preview), its sizes, a dovetail's
// locating pins, how it stands on the machine. They are the first holding's values and the
// tables' own cells: the tables below ("All parts, members, datums and holdings") still hold
// everything, for what a kind's page does not show. A template without a kind (a file written
// before it was kept) asks for one.

#pragma once

#include "Units.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/document/Workholding.hpp>

#include <QDialog>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QToolButton;
class QTreeWidget;
class QDoubleSpinBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QTableWidget;
class QSpinBox;
class QVBoxLayout;
class QWidget;

namespace ocam::gui {

class OcctView;
class PartTable;

namespace test {
class WorkholdingLibraryDialogProbe;
}

class WorkholdingLibraryDialog : public QDialog {
    Q_OBJECT
    friend class test::WorkholdingLibraryDialogProbe;

public:
    explicit WorkholdingLibraryDialog(QWidget* parent = nullptr);

    /// Shows a "Use for <setup>" button that passes the selected template to `handler`.
    void setUseHandler(const QString& setupName,
                       std::function<void(const document::WorkholdingPackage&)> handler);

    /// Selects a template by id.
    void selectTemplate(const Uuid& id);

    /// The template as edited (with its part files).
    document::WorkholdingPackage editedPackage() const;
    /// Shows or hides the Advanced section (parts, members, datums, holdings).
    void showAdvanced(bool on);
    /// The "Use the jaw tops' direction" button: up as the jaw tops face.
    bool useSeatUp();

protected:
    void reject() override;
    void done(int result) override;

private:
    struct Item {
        document::WorkholdingPackage package;
        std::filesystem::path file; ///< Empty until saved.
    };
    /// Lengths are shown in the default unit (Preferences) and kept in mm.
    const LengthUnit unit_ = preferredUnit();
    std::map<QString, double> exactLengths_; ///< What lengthText() wrote -> mm.
    enum class Pick { None, Datum, PointOnFace, Up, Role, Pins };
    /// A datum the kind's page asks for: a column of the first holding (or the mount).
    struct RoleRow {
        int column = 0;
        QWidget* row = nullptr;
        QLabel* label = nullptr;
        QComboBox* combo = nullptr;
        QPushButton* pick = nullptr;
    };

    void buildUi();
    void reloadList(const std::optional<Uuid>& selectId = std::nullopt);
    /// The tree from items_: each chuck with the jaw sets that fit it under it, and the sets that
    /// fit no chuck after everything else.
    void fillList();
    /// Selects item `row` in the tree without telling anyone: a jaw set where it was last
    /// selected when it is still there, else in its first place.
    void showInList(int row);
    /// A row of the tree was chosen: its item, and the chuck it is under.
    void onListSelection();
    /// Shows items_[row] in the editor and the tree. False when the user stays on the unsaved
    /// changes.
    bool selectItem(int row);
    void loadEditor(const Item& item);
    void markDirty();
    void updateIssues();
    bool saveCurrent();
    bool confirmDiscard();
    void newTemplate();
    void duplicateCurrent();
    void deleteCurrent();
    void importTemplate();
    void exportCurrent();
    Item* currentItem();
    const Item* currentItem() const;

    // Parts.
    void importParts();
    void addParts(std::vector<document::SolidPart> parts);
    void addPartRow(const document::WorkholdingPart& part);
    void mergeSelectedParts();
    void removeSelectedParts();
    std::vector<document::WorkholdingPart> editedParts() const;
    /// The part's model, read from its file (its sub-shape indices are the ones stored).
    const cad::Model* modelOf(const std::string& sha256);

    // Members.
    void addMemberRow(const document::WorkholdingMember& member);
    std::vector<document::WorkholdingMember> editedMembers() const;
    /// Member names changed in the table: parts, datums and links follow; carriers refilled.
    void membersEdited();

    // Datums.
    void addDatum(document::WorkholdingDatum datum);
    std::string uniqueDatumName(const std::string& base) const;
    void refreshDatumTable();
    void datumSelected();
    void datumFormEdited();
    void renameDatum(const std::string& from, const std::string& to);
    /// Refills the combos that choose datums (holdings, mount, the datum form).
    void refreshDatumChoices();

    // Holdings.
    void addHoldingRow(const document::StockHolding& holding);
    /// Lengths in text (slot positions, parallels' thicknesses) [mm]: as shown in unit_, and as
    /// read. One that was shown is read back exactly.
    QString lengthText(double mm);
    std::optional<double> lengthOf(const QString& text) const;
    /// A slot position, "along" or "along:across" [mm]; nullopt when it is not one.
    QString slotText(double along, double across);
    std::optional<std::pair<double, double>> slotPosition(const QString& entry) const;
    /// A parallel's thickness [mm] as typed; nullopt when it is not one.
    std::optional<double> parallelThickness(const QString& entry) const;
    std::vector<document::StockHolding> editedHoldings() const;
    /// Whether the kind shown keeps the parallels' sizes: a vise, one set up by hand, or no kind
    /// chosen. They stay in the fields while the kind is another.
    bool takesParallelSizes() const;
    /// What is typed in the holdings table and cannot be read, as issues: slot positions that
    /// are not numbers (they are not in the edited holdings) and sizes that are not (they would
    /// be 0 there).
    QStringList unreadSlotPositions() const;

    // The simple part: the wizard, the opening range, the slider and the trial stock.
    /// The template's parts with their files and models, for the wizard.
    std::pair<document::WorkholdingPackage, std::map<std::string, cad::Model>>
    packageFromParts(const std::string& name, std::vector<document::SolidPart> parts) const;
    /// Runs the setup wizard on `start`; true when it set something up (in `result`).
    bool runWizard(const document::WorkholdingPackage& start,
                   const std::map<std::string, cad::Model>& models,
                   document::WorkholdingPackage& result);
    void setUpWithWizard();
    void newFromPackage(document::WorkholdingPackage package);
    /// The summary, opening range, grip depth and slider from the edited template.
    void refreshSimple();
    /// The kind chosen; nullopt while none is.
    std::optional<document::FixtureType> shownType() const;
    /// The kind's page from the edited template: which rows it has, their names and values.
    void refreshTypePage(const document::WorkholdingTemplate& w);
    /// Which sections show, by the kind chosen and the "All parts..." toggle.
    void updateSectionVisibility();
    /// A face, edge or vertex clicked for the datum row being picked; the note to show.
    QString pickedForRole(const document::WorkholdingPart& part, const cad::Model& model,
                          cad::SubShapeType type, int index);
    /// Chooses the first holding's datum for a role (a collet's bore axis is its gripping face
    /// too).
    void setRoleDatum(int column, const QString& datum);
    /// A locating pin clicked: its slot added to the first holding; the note to show.
    QString pickedPin(const document::WorkholdingPart& part, cad::SubShapeType type, int index);
    /// The pins table from the first holding's slot positions as typed.
    void showPins(const QString& positions);
    /// The pins table edited: the first holding's slot positions follow.
    void pinsEdited();
    void openingRangeEdited();

    // Up: which axis of the model points out of the fixture.
    /// Shows `direction` in the combo (an axis, or the exact direction as its own entry).
    void showUp(const Vec3& direction);
    /// Sets up as the user did (marks the template changed, redraws).
    void setUp(const Vec3& direction);
    Vec3 shownUp() const;
    /// Up from a face or edge picked on a part; `ask` whether to keep a direction off the axes.
    QString applyUpPick(const document::WorkholdingPart& part, const cad::Model& model,
                        cad::SubShapeType type, int index, bool ask);
    void refreshUpWarning(const document::WorkholdingTemplate& w);

    // Preview.
    void startPick(Pick mode);
    void previewPicked();
    void updatePreview();
    void rebuildJog();

    std::vector<Item> items_;
    int currentRow_ = -1;       ///< The index in items_.
    std::optional<Uuid> under_; ///< The chuck whose copy of a jaw set is selected in the tree.
    bool dirty_ = false;
    bool loading_ = false;
    std::map<std::string, std::string> files_; ///< sha256 -> STEP bytes of the edited template
    std::map<std::string, cad::Model> models_; ///< sha256 -> its model
    std::vector<document::WorkholdingPart> partData_; ///< Per parts table row (id, file).
    std::vector<std::string> memberNames_;            ///< Per members table row, as last seen.
    std::vector<document::WorkholdingDatum> datums_;
    std::map<std::string, double> jogTravel_;
    std::vector<int> viewShown_; ///< Per part: shown (1), hidden (0) or as set (-1). View only.
    Pick pick_ = Pick::None;
    bool previewFitted_ = false;

    QTreeWidget* list_ = nullptr;
    QWidget* editor_ = nullptr;
    // The kind and its page.
    QComboBox* type_ = nullptr;
    QLabel* typeNote_ = nullptr;
    QGroupBox* holdsBox_ = nullptr;
    QFormLayout* holdsForm_ = nullptr;
    QGroupBox* sizeBox_ = nullptr;
    QFormLayout* sizeForm_ = nullptr;
    QGroupBox* pinsBox_ = nullptr;
    QGroupBox* machineBox_ = nullptr;
    QGroupBox* jawsBox_ = nullptr;
    std::vector<RoleRow> roles_;
    int pickRole_ = 0; ///< The row being picked (its column).
    QWidget* anchorRow_ = nullptr;
    QComboBox* anchor_[3] = {nullptr, nullptr, nullptr};
    QLabel* asRead_ = nullptr;
    QLabel* membersNote_ = nullptr;
    QLabel* result_ = nullptr;
    QDoubleSpinBox* tenonWidth_ = nullptr;
    QComboBox* fixedFlank_ = nullptr; ///< The first holding's, kept in its table cell.
    QDoubleSpinBox* tenonDepth_ = nullptr;
    QDoubleSpinBox* floorClearance_ = nullptr;
    QDoubleSpinBox* slotWidth_ = nullptr;
    QTableWidget* pins_ = nullptr;
    QPushButton* pickPins_ = nullptr;
    QLabel* openingLabel_ = nullptr;
    QLabel* rangeLabel_ = nullptr;
    QWidget* rangeRow_ = nullptr;
    QDoubleSpinBox* minOpening_ = nullptr;
    QDoubleSpinBox* maxOpening_ = nullptr;
    QDoubleSpinBox* gripDepth_ = nullptr;
    QDoubleSpinBox* parallelIncrement_ = nullptr;
    QLineEdit* parallelThicknesses_ = nullptr; ///< Separated by commas, each with its unit.
    QDoubleSpinBox* parallelLength_ = nullptr;
    QToolButton* advancedToggle_ = nullptr;
    QWidget* advanced_ = nullptr;
    QWidget* openingBar_ = nullptr;
    QSlider* opening_ = nullptr;
    QLabel* openingValue_ = nullptr;
    QCheckBox* trial_ = nullptr;
    QDoubleSpinBox* trialSize_[3] = {nullptr, nullptr, nullptr};
    QLabel* trialLabel_[3] = {nullptr, nullptr, nullptr};
    QLineEdit* name_ = nullptr;
    QLineEdit* description_ = nullptr;
    QComboBox* up_ = nullptr;
    QPushButton* pickUp_ = nullptr;
    QPushButton* flipUp_ = nullptr;
    QWidget* upWarningRow_ = nullptr;
    QLabel* upWarning_ = nullptr;
    QPushButton* useSeatUp_ = nullptr;
    std::optional<Vec3> seatUp_;  ///< The jaw tops' direction while it disagrees with up.
    std::optional<Vec3> exactUp_; ///< An up off the model's axes: the combo's 7th entry.
    QComboBox* mount_ = nullptr;
    PartTable* parts_ = nullptr;
    QTableWidget* members_ = nullptr;
    QTableWidget* datumTable_ = nullptr;
    QWidget* datumForm_ = nullptr;
    QFormLayout* datumLayout_ = nullptr;
    QLineEdit* datumName_ = nullptr;
    QComboBox* datumMember_ = nullptr;
    QDoubleSpinBox* datumPoint_[3] = {nullptr, nullptr, nullptr};
    QDoubleSpinBox* datumDirection_[3] = {nullptr, nullptr, nullptr};
    QComboBox* datumFrom_ = nullptr;
    QComboBox* datumTo_ = nullptr;
    QComboBox* datumAlong_ = nullptr;
    QDoubleSpinBox* datumDistance_ = nullptr;
    QTableWidget* holdings_ = nullptr;
    // Jaws (DL-0069): a chuck that takes jaw sets, or a jaw set.
    QComboBox* jawRole_ = nullptr; ///< 0 none, 1 a chuck taking jaw sets, 2 a jaw set.
    QLineEdit* jawInterface_ = nullptr;
    QWidget* chuckJawRows_ = nullptr;
    QComboBox* jawSeat_ = nullptr; ///< A chuck's seat on master jaw 1, or an option's seat.
    /// The "Jaw seat" rows of the chuck's and the jaw set's forms: jawSeat_ sits in the one the
    /// role shows, the rows themselves stay put.
    QWidget* chuckSeatSlot_ = nullptr;
    QWidget* setSeatSlot_ = nullptr;
    QListWidget* topJaws_ = nullptr;
    QWidget* jawSetRows_ = nullptr;
    QComboBox* jawKind_ = nullptr;
    QDoubleSpinBox* jawInward_[3] = {nullptr, nullptr, nullptr};
    QComboBox* jawFront_ = nullptr;
    /// A jaw set's options (the ways it goes on, as a vise's holdings): the list, the one shown
    /// (its seat, inward and steps in the fields below), and the others as last edited.
    QComboBox* jawOption_ = nullptr;
    QLineEdit* jawOptionName_ = nullptr;
    std::vector<document::JawOption> jawOptionData_;
    int jawOptionShown_ = -1;
    QTableWidget* jawSteps_ = nullptr;
    /// The option the fields show, as edited.
    document::JawOption shownJawOption() const;
    /// Keeps the fields in jawOptionData_, then shows option `index`.
    void showJawOption(int index);
    void buildJawsUi(QVBoxLayout* into);
    void loadJaws(const document::WorkholdingTemplate& w);
    void editedJaws(document::WorkholdingTemplate& w) const;
    void refreshTopJaws();
    void addJawStepRow(const document::JawStep& step);
    void updateJawRows();
    OcctView* preview_ = nullptr;
    QFormLayout* jogForm_ = nullptr;
    std::map<std::string, QSlider*> jog_;
    QLabel* pickNote_ = nullptr;
    QPushButton* pickDatum_ = nullptr;
    QPushButton* pickPoint_ = nullptr;
    QLabel* issues_ = nullptr;
    QPushButton* save_ = nullptr;
    QPushButton* delete_ = nullptr;
    QPushButton* use_ = nullptr;
    std::function<void(const document::WorkholdingPackage&)> useHandler_;
};

} // namespace ocam::gui
