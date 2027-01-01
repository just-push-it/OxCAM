// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Sets up a setup's workholding (DL-0035, DL-0069): what holds the stock (a vise, a chuck, a
// fixture, from the project or the library) and, on a chuck with a jaw mount, which jaws; what the
// project has copied in, and whether the library's copy differs; how it holds the stock (the jaw
// position, the grip, the step, the offset from the stop face, the soft jaws' bore); with a view of
// the stock held. It edits a snapshot of the document: OK hands it back
// (Document::takeWorkholding), Cancel leaves the project as it was.

#pragma once

#include "WorkholdingLibrary.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Units.hpp>

#include <QDialog>
#include <QPointer>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QCheckBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QPushButton;
class QThread;
class QTreeWidget;
class QVBoxLayout;

namespace ocam::gui {

class OcctView;
class UnitSpinBox;

namespace test {
class WorkholdingSetupDialogProbe;
}

class WorkholdingSetupDialog : public QDialog {
    Q_OBJECT
    friend class test::WorkholdingSetupDialogProbe;

public:
    WorkholdingSetupDialog(const document::Document& doc, const Uuid& setupId, LengthUnit unit,
                           QWidget* parent = nullptr);
    ~WorkholdingSetupDialog() override;

    /// The document as set up here (a snapshot of the one it was opened on).
    const document::Document& edited() const noexcept { return doc_; }
    const Uuid& setupId() const noexcept { return setupId_; }
    /// The document as it was when its soft jaws were last generated here (DL-0145), for the
    /// project to generate the same; null when they were not, or are not used any more.
    const document::Document* softJawsFrom() const noexcept;

    /// Takes the library's template of this name into the project's copy (a copy's Update
    /// button); false when there is none.
    bool updateCopy(const QString& name);

    bool eventFilter(QObject* watched, QEvent* event) override;
    void done(int result) override;

protected:
    /// Enter in a field takes its value; the window stays open.
    void keyPressEvent(QKeyEvent* event) override;

private:
    void reloadLibrary();
    void rebuild();
    void fillHoldings();
    void fillJaws();
    void fillCopies();
    /// How the workholding holds the stock: the fields of the setup's placement.
    void fillPlacement();
    /// Rebuilds once the current signal has returned (its widget is replaced) and nothing in the
    /// window is in use: a field takes its value as the mouse is pressed on a button, which must
    /// still be there when it is released.
    void rebuildLater();
    void rebuildWhenFree();
    /// Changes the setup's workholding in the snapshot, then rebuilds; false when refused (said).
    /// Picking stops ends, unless the change is one of `Picking`.
    enum class Picking { Ends, GoesOn };
    bool place(const std::string& label,
               const std::function<void(document::SetupWorkholding&)>& change,
               Picking picking = Picking::Ends);
    /// Lets `box` take the formula of the setup's field `key` (DL-0126, #345), set in the snapshot;
    /// `prepare` makes a field the setup has not yet (setupFieldFormula).
    void takeFormula(UnitSpinBox* box, const std::string& key,
                     std::function<void(document::Setup&)> prepare = {});
    /// The parallels under the stock in a vise that takes them (DL-0144): their height, or none,
    /// and with one their thickness.
    void addParallels(QFormLayout* form, const document::WorkholdingTemplate& vise,
                      const document::StockHolding& holding, const document::SetupWorkholding& w);
    /// A vise with soft jaws (DL-0145): how they are cut to the part, and Generate.
    void addSoftJaws(QFormLayout* form, const document::WorkholdingTemplate& vise,
                     const document::StockHolding& holding, const document::SoftJaws& soft);
    /// Whether clicks in the preview pick stops of the soft jaws (#578): the jaws are not drawn.
    /// Any change but to the stops ends it, and so does Generate unless it refuses a stop.
    void pickStops(bool on);
    void stopClicked();
    void generateSoftJaws();
    /// The reliefs in the soft jaws (#578), a row each, and the selected one's fields under them.
    /// They are found on a worker; until then the list has the ones before.
    void addReliefs(QFormLayout* form);
    void findReliefs();
    void stopFindingReliefs();
    void reliefsFound(std::vector<document::SoftJawReliefRow> rows);
    /// Fills the list and the fields; waits for the mouse button and an open list to let go.
    void showReliefs();
    void fillReliefFields();
    void selectRelief(std::optional<std::size_t> row, bool scroll);
    /// Turns and zooms the view to the selected row's spot.
    void turnToRelief();
    /// A click on a spot of the part selects its row.
    void reliefClicked();
    void lightSpots();
    /// Whether the next click in the preview adds a relief at the corner or the wall it is on; the
    /// jaws are not drawn.
    void addRelief(std::optional<document::SoftJawReliefRow::Kind> kind);
    void addedReliefClicked();
    bool isPicking() const { return pickingStops_ || addingRelief_; }
    /// Gives the corner of `row` this size and wall, in the snapshot and in the list; false when
    /// refused (said).
    bool setRelief(const document::SoftJawReliefRow& row, double size, int into);
    /// The face of the part as it is now that a missing corner is cut into; 0: both, or gone too.
    int intoOf(const document::SoftJawReliefRow& gone) const;
    /// Gives the wall relief of `row` its depth, from and to.
    bool setWall(const document::SoftJawReliefRow& row);
    /// Whether it is on the list only because the user put it there.
    bool isAdded(const document::SoftJawReliefRow& row) const;
    void removeRelief(const document::SoftJawReliefRow& row);
    void keepSolid(const document::SoftJawReliefRow& row, bool on);
    /// Whether the jaw is to stay solid behind the part's overhang at this stop; asks.
    bool keepSolidAt(int face);
    /// Changes the soft jaws' bore. The project file needs its depth and clamping diameter (and a
    /// typed diameter) more than 0, so until they are the bore is kept here (softDraft_), shown in
    /// the fields, and the setup has none.
    void placeSoftBore(const std::function<void(document::SoftBore&)>& apply);
    void updatePreview();
    void holdingChosen();
    void jawsChosen();
    void copySelected();
    /// A chuck that takes jaw sets and has none on: puts the first that fits on it, from `earlier`
    /// (the project's templates before the chuck changed), else from the library.
    void pickJaws(const std::vector<document::WorkholdingTemplate>& earlier);
    /// The library's entry of a template id, or null.
    const document::WorkholdingPackage* inLibrary(const Uuid& id) const;
    /// Puts a library template into the snapshot and on the setup (a jaw set: on its chuck).
    bool useFromLibrary(const document::WorkholdingPackage& package);
    const document::Setup& setup() const;

    document::Document doc_;
    Uuid setupId_;
    LengthUnit unit_;
    std::vector<WorkholdingLibrary::Entry> library_;
    bool filling_ = false;
    bool rebuildPending_ = false;
    bool rebuildWaits_ = false; ///< For the window to be free.
    bool mouseDown_ = false;    ///< Pressed in this window.
    bool generating_ = false;
    bool fitted_ = false;
    bool pickingStops_ = false;
    std::optional<document::SoftJawReliefRow::Kind> addingRelief_;
    std::optional<int> refusedStop_; ///< The face the last refusal was about, until stops change.
    std::vector<document::SoftJawReliefRow> reliefRows_;
    /// Found, but not on the list yet.
    std::optional<std::vector<document::SoftJawReliefRow>> reliefsNext_;
    std::optional<document::SoftJawReliefRow> relief_; ///< The selected row.
    /// What reliefRows_ are, or are being, found for.
    std::optional<std::pair<document::Setup, document::WorkholdingTemplate>> reliefsFor_;
    std::vector<std::pair<QThread*, std::shared_ptr<CancelToken>>> reliefWork_; ///< Last: current.
    bool reliefsWait_ = false; ///< For the window to be free.
    QPointer<QTreeWidget> reliefs_;
    QPointer<QFormLayout> reliefFields_;
    std::optional<document::SoftBore> softDraft_;
    std::optional<document::Document> softJawsFrom_;

    QTreeWidget* holdings_ = nullptr;
    QGroupBox* jawsBox_ = nullptr;
    QTreeWidget* jaws_ = nullptr;
    QLabel* otherJaws_ = nullptr;
    QGroupBox* placementBox_ = nullptr;
    QVBoxLayout* placementLayout_ = nullptr;
    QWidget* placement_ = nullptr;
    QTreeWidget* copies_ = nullptr;
    QPushButton* update_ = nullptr;
    QPushButton* save_ = nullptr;
    OcctView* preview_ = nullptr;
    QCheckBox* stockShown_ = nullptr;
    QCheckBox* partShown_ = nullptr;
    QCheckBox* holdingShown_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* problem_ = nullptr;
};

} // namespace ocam::gui
