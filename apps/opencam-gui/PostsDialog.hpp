// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Libraries > Posts (#262): the post processors in one place. The list groups the built-in posts,
// the user's own (PostLibrary's folder, "My posts") and the posts the open project carries
// (Project::posts, DL-0039); a file of My posts that does not load is listed with its error. The
// details pane shows the selected post's manifest, options, file and the library machines that
// use it as their default. Built-in posts are never changed in place: they are copied to My
// posts to be customized. Copying and renaming change only the manifest's id and name. My posts
// can be renamed, deleted (to the trash), imported and exported, and edited in the post editor
// (PostEditor) or an external one; the list follows changes made to the folder outside OxCAM.
// For the project's posts it says whether they differ from My posts, and updates a project copy
// from the library (one undo step) or saves it to My posts. Under the details, the program
// options of a built-in post or one of My posts are edited and saved as the user's defaults for
// that post (#315, PostLibrary::userDefaults), or dropped for the post's own.
//
// Ids: built-in post ids are reserved (#261). A file of My posts with one (made outside OxCAM) is
// not loaded: it is listed, marked, with the reason, and Rename gives it an id of its own. The
// manager makes no such file: copies, new posts, renames and imports get ids of their own.

#pragma once

#include "PostOptionsForm.hpp"

#include <ocam/document/Project.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/post/Engine.hpp>

#include <QDialog>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QFileSystemWatcher;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTextBrowser;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace ocam::gui {

class PostEditor;

namespace test {
class PostsDialogProbe;
}

class PostsDialog : public QDialog {
    Q_OBJECT
    friend class test::PostsDialogProbe;

public:
    /// What the dialog may read and change of the window's project.
    struct ProjectHooks {
        /// The open project; nullptr when there is none (no "In this project" group).
        std::function<const document::Project*()> project;
        /// Changes the project as one undo step labelled `label`; false when refused (the user
        /// was told why).
        std::function<bool(const std::string& label,
                           const std::function<void(document::Project&)>& change)>
            change;
        /// True while the project may not change (the simulation is open); none: never.
        std::function<bool()> locked;
    };
    explicit PostsDialog(ProjectHooks project, QWidget* parent = nullptr);
    ~PostsDialog() override;

    /// Closes the post editors it opened first (they ask about unsaved edits); stays open when
    /// one is kept.
    void reject() override;

private:
    enum class Group { BuiltIn, Mine, Project };
    struct Row {
        Group group = Group::BuiltIn;
        std::string id;   ///< The manifest's id, else the file name without ".js".
        std::string name; ///< The manifest's name, else the file name.
        std::optional<post::PostScript> post; ///< None when it does not load.
        std::string source;
        std::string error;          ///< Why it does not load.
        bool builtinId = false;     ///< My posts: not loaded for its built-in post's id.
        std::filesystem::path file; ///< My posts: its file.
        int projectIndex = -1;      ///< In this project: its index in Project::posts.
        QString modified;           ///< My posts: the file's date.
        QString key;                ///< Selects it in the list ("builtin:<id>", ...).
    };

    /// Reads the three groups again and refills the list, selecting `key` (else what was
    /// selected).
    void reload(const QString& key = QString());
    void fillList();
    void showDetails();
    QString detailsHtml(const Row& row) const;
    const Row* selected() const;
    const Row* find(const QString& key) const;
    void updateButtons();
    void watchFolder();

    /// The library machines whose default post is `id`, by name.
    QStringList machinesUsing(const std::string& id) const;
    /// The My posts row with the id `id` that loads, or nullptr.
    const Row* mineWithId(const std::string& id) const;

    // What the buttons do, without asking (the checks call these): each returns the file
    // written or whether it worked, with why not in `why`.
    std::optional<std::filesystem::path> copyToMine(const Row& row, const std::string& id,
                                                    const std::string& name, QString* why);
    bool renameMine(const Row& row, const std::string& id, const std::string& name,
                    bool updateMachines, QString* why);
    bool deleteMine(const Row& row, QString* why);
    /// Closes the editor of `file`, if one is open (it asks about unsaved edits). False, with
    /// `why` empty, when the user keeps it open.
    bool closeEditor(const std::filesystem::path& file, QString* why);
    std::optional<std::filesystem::path> createPost(const std::string& id, const std::string& name,
                                                    bool lathe, QString* why);
    /// Imports a .js file that loads into My posts, under an id of its own (its id, else
    /// "<id>-copy").
    std::optional<std::filesystem::path> importPost(const std::filesystem::path& from,
                                                    QString* why);
    bool exportPost(const Row& row, const std::filesystem::path& to, QString* why);
    /// Replaces the project's copy with the My posts post of the same id (one undo step).
    bool updateFromLibrary(const Row& row, QString* why);
    /// Saves a project post that My posts lacks to My posts, as it is.
    std::optional<std::filesystem::path> saveToMine(const Row& row, QString* why);
    /// Opens the post editor on the row (read-only for built-in and project posts).
    PostEditor* openEditor(const Row& row);

    // Your defaults for the selected post's program options (#315), in the options form under
    // the details: for the built-in posts and My posts that load.
    const Row* defaultsRow() const;
    /// Shows the selected post's options from your defaults. Without `force`, values changed and
    /// not saved stay while the same post is selected.
    void showOptions(bool force);
    static PostOptionsForm::Layer yourDefaultsLayer(Json values);
    /// Saves the values of the form as your defaults for the selected post.
    bool saveDefaults(QString* why);
    /// Removes your defaults for the selected post: each option takes the post's own default.
    bool usePostDefaults(QString* why);

    // The buttons: ask, then do the above.
    void copySelected();
    void renameSelected();
    void deleteSelected();
    void newPost();
    void importPosts();
    void exportSelected();
    void openFolder();
    void editSelected();
    void openExternal();
    void updateSelected();
    void saveSelectedToMine();

    ProjectHooks project_;
    std::vector<Row> rows_;
    /// A library machine and the post it posts with when a setup names none.
    struct MachineUse {
        std::string name;
        std::string post; ///< the machine's post, or the built-in one for its kinematics
    };
    /// The library's machines, read with the rows.
    std::vector<MachineUse> machines_;
    std::map<std::filesystem::path, QPointer<PostEditor>> editors_;

    QLineEdit* search_ = nullptr;
    QComboBox* kind_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QTextBrowser* details_ = nullptr;
    QPushButton* copy_ = nullptr;
    QPushButton* rename_ = nullptr;
    QPushButton* delete_ = nullptr;
    QPushButton* edit_ = nullptr;
    QPushButton* external_ = nullptr;
    QPushButton* export_ = nullptr;
    QPushButton* update_ = nullptr;
    QPushButton* saveToMine_ = nullptr;
    QGroupBox* optionsBox_ = nullptr;
    PostOptionsForm* options_ = nullptr;
    QPushButton* saveDefaults_ = nullptr;
    QPushButton* postDefaults_ = nullptr;
    QString optionsKey_;        ///< The row the options form shows.
    std::string optionsSource_; ///< Its post's source then.
    bool optionsChanged_ = false;
    QFileSystemWatcher* watcher_ = nullptr;
    QTimer* reloadSoon_ = nullptr;
};

} // namespace ocam::gui
