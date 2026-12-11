// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Folders of a setup's operations (#194): they only group the operations, so the setup's order
// of operations stays the machining order and is always the order the tree shows; projects
// without folders read and write as before; each command is one undo step.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>
#include <fmt/ranges.h>

#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;

namespace {

std::string fixture(const char* name) {
    const std::u8string text = (std::filesystem::path(OCAM_FIXTURE_DIR) / name).u8string();
    return std::string(text.begin(), text.end());
}

cmd::CommandError refused(Document& doc, std::string_view name, const Json& args) {
    try {
        (void)cmd::run(doc, name, args);
    } catch (const cmd::CommandError& e) {
        return e;
    }
    FAIL("expected " << name << " to be refused");
    return cmd::CommandError(ErrorCode::Internal, "", "", "");
}

using Names = std::vector<std::string>;

/// hole_levels.step with setups Op 1 and Op 2 and drills A to F in Op 1, each drilling the 6 mm
/// holes with a 6 mm drill (its Default preset), so the setup posts.
struct Program {
    Document doc;

    Program() : doc(cmd::newProject(Json{{"name", "Plate"}})) {
        (void)cmd::run(doc, "model.import", Json{{"path", fixture("hole_levels.step")}});
        (void)cmd::run(doc, "setup.add", Json{{"name", "Op 1"}});
        (void)cmd::run(doc, "setup.add", Json{{"name", "Op 2"}});
        (void)cmd::run(doc, "tool.add",
                       Json{{"type", "drill"},
                            {"diameter", fixtures::hole_levels::kDiameter},
                            {"name", "6 mm drill"}});
        std::string sixMm;
        const Json holes = cmd::query(doc, "model.holes", Json{{"setup", "Op 1"}});
        for (const Json& h : holes.at("holes")) {
            if (std::abs(h.at("diameter").get<double>() - fixtures::hole_levels::kDiameter) <
                1e-6) {
                sixMm = h.at("id").get<std::string>();
            }
        }
        REQUIRE_FALSE(sixMm.empty());
        for (const char* name : {"A", "B", "C", "D", "E", "F"}) {
            (void)cmd::run(doc, "operation.add",
                           Json{{"setup", "Op 1"},
                                {"type", "drill"},
                                {"name", name},
                                {"geometry", {{"same_size_as", sixMm}}}});
        }
    }

    const Setup& setup(const char* name) const {
        for (const Setup& s : doc.project().setups) {
            if (s.name == name) {
                return s;
            }
        }
        FAIL("no setup " << name);
        return doc.project().setups.front();
    }
    /// The operations in the setup's order (the machining order).
    Names names(const char* setupName) const {
        Names out;
        for (const Operation& op : setup(setupName).operations) {
            out.push_back(op.name);
        }
        return out;
    }
    std::string nameOf(const Setup& s, const Uuid& id) const {
        for (const Operation& op : s.operations) {
            if (op.id == id) {
                return op.name;
            }
        }
        if (const OperationFolder* f = findFolder(s, id)) {
            return f->name;
        }
        return "?";
    }
    /// The tree as text: "A [F1: B C] D".
    std::string tree(const char* setupName) const {
        const Setup& s = setup(setupName);
        std::function<std::string(const std::vector<SetupItem>&)> text =
            [&](const std::vector<SetupItem>& items) {
                std::string out;
                for (const SetupItem& item : items) {
                    if (!out.empty()) {
                        out += ' ';
                    }
                    if (item.isFolder) {
                        const std::string inner = text(item.items);
                        out += "[" + nameOf(s, item.id) + (inner.empty() ? "" : ": " + inner) + "]";
                    } else {
                        out += nameOf(s, item.id);
                    }
                }
                return out;
            };
        return text(setupTree(s));
    }
    /// The tree's operations in its order: always the setup's order.
    bool treeIsOrder(const char* setupName) const {
        const Setup& s = setup(setupName);
        Names inTree;
        std::function<void(const std::vector<SetupItem>&)> walk =
            [&](const std::vector<SetupItem>& items) {
                for (const SetupItem& item : items) {
                    if (item.isFolder) {
                        walk(item.items);
                    } else {
                        inTree.push_back(nameOf(s, item.id));
                    }
                }
            };
        walk(setupTree(s));
        return inTree == names(setupName);
    }
    Json run(std::string_view name, const Json& args) { return cmd::run(doc, name, args); }
};

} // namespace

TEST_CASE("a folder groups operations where the first of them was, in their order",
          "[document][commands][folders]") {
    Program f;
    const Json r =
        f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "Bores"}, {"operations", {"E", "B"}}});
    CHECK(r.at("name") == "Bores");
    CHECK(r.at("operations") == Json::array({"B", "E"}));
    CHECK(f.tree("Op 1") == "A [Bores: B E] C D F");
    CHECK(f.names("Op 1") == Names{"A", "B", "E", "C", "D", "F"});
    CHECK(f.doc.undoLabel() == "New folder Bores");
    (void)cmd::runAction(f.doc, "undo", Json::object());
    CHECK(f.tree("Op 1") == "A B C D E F");

    SECTION("nested, and an empty one at the end of the setup") {
        (void)f.run("folder.add",
                    Json{{"setup", "Op 1"}, {"name", "Bores"}, {"operations", {"B", "C", "D"}}});
        (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "Deep"}, {"operations", {"C"}}});
        (void)f.run("folder.add", Json{{"setup", "Op 1"}});
        CHECK(f.tree("Op 1") == "A [Bores: B [Deep: C] D] E F [Folder]");
        CHECK(f.treeIsOrder("Op 1"));
        const Json setup = cmd::query(f.doc, "setup.get", Json{{"setup", "Op 1"}});
        CHECK(setup.at("tree").at(1).at("folder") == "Bores");
        CHECK(setup.at("operations").at(2).at("folder") == "Deep");
    }
    SECTION("grouping a folder takes it with what is in it") {
        (void)f.run("folder.add",
                    Json{{"setup", "Op 1"}, {"name", "Inner"}, {"operations", {"C", "D"}}});
        (void)f.run("folder.add", Json{{"setup", "Op 1"},
                                       {"name", "Outer"},
                                       {"operations", {"F"}},
                                       {"folders", {"Inner"}}});
        CHECK(f.tree("Op 1") == "A B [Outer: [Inner: C D] F] E");
        CHECK(f.treeIsOrder("Op 1"));
        CHECK(refused(f.doc, "folder.add",
                      Json{{"setup", "Op 1"}, {"parent", "Inner"}, {"folders", {"Outer"}}})
                  .path() == "/parent");
    }
    SECTION("only what is in the setup") {
        CHECK(refused(f.doc, "folder.add", Json{{"setup", "Op 2"}, {"operations", {"A"}}}).path() ==
              "/operations/0");
        CHECK(refused(f.doc, "folder.add", Json{{"setup", "Op 1"}, {"folders", {"A"}}}).path() ==
              "/folders/0");
    }
}

TEST_CASE("folders read and write with the project; a project without them as before",
          "[document][commands][folders][io]") {
    Program f;
    const Json without = toJson(f.doc.project());
    for (const Json& s : without.at("setups")) {
        CHECK_FALSE(s.contains("folders"));
        for (const Json& op : s.at("operations")) {
            CHECK_FALSE(op.contains("folder"));
        }
    }
    CHECK(toJson(projectFromJson(without)) == without);

    (void)f.run("folder.add",
                Json{{"setup", "Op 1"}, {"name", "Bores"}, {"operations", {"B", "C", "D"}}});
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "Deep"}, {"operations", {"C"}}});
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "Later"}, {"before", "E"}});
    REQUIRE(f.tree("Op 1") == "A [Bores: B [Deep: C] D] [Later] E F");
    const Json with = toJson(f.doc.project());
    const Project back = projectFromJson(with);
    CHECK(back == f.doc.project());
    CHECK(toJson(back) == with);
    CHECK(back.validate().empty());

    SECTION("a file whose folder runs are broken is read in the tree's order") {
        Json broken = with;
        Json& ops = broken.at("setups").at(0).at("operations");
        std::swap(ops.at(2), ops.at(4)); // C (in Deep) and E (top level)
        const Project read = projectFromJson(broken);
        Names order;
        for (const Operation& op : read.setups.at(0).operations) {
            order.push_back(op.name);
        }
        CHECK(order == Names{"A", "B", "D", "C", "E", "F"});
    }
    SECTION("a duplicated setup has folders of its own") {
        (void)f.run("setup.duplicate", Json{{"setup", "Op 1"}, {"name", "Op 3"}});
        CHECK(f.tree("Op 3") == "A [Bores: B [Deep: C] D] [Later] E F");
        CHECK(f.doc.project().validate().empty());
        CHECK(f.setup("Op 3").folders.front().id != f.setup("Op 1").folders.front().id);
    }
}

TEST_CASE("operations move into, out of and between folders in the order shown",
          "[document][commands][folders][organize]") {
    Program f;
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B", "C"}}});
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F2"}, {"operations", {"E"}}});
    REQUIRE(f.tree("Op 1") == "A [F1: B C] D [F2: E] F");

    SECTION("into a folder, at its end") {
        (void)f.run("operation.move", Json{{"operation", "A"}, {"folder", "F2"}});
        CHECK(f.tree("Op 1") == "[F1: B C] D [F2: E A] F");
    }
    SECTION("in front of an operation of a folder: into that folder") {
        (void)f.run("operation.move", Json{{"operation", "F"}, {"before", "C"}});
        CHECK(f.tree("Op 1") == "A [F1: B F C] D [F2: E]");
    }
    SECTION("out of a folder: in front of a folder, or to the top level") {
        (void)f.run("operation.move", Json{{"operation", "C"}, {"before", "F2"}});
        CHECK(f.tree("Op 1") == "A [F1: B] D C [F2: E] F");
        (void)f.run("operation.move", Json{{"operation", "B"}, {"folder", ""}});
        CHECK(f.tree("Op 1") == "A [F1] D C [F2: E] F B");
    }
    SECTION("between folders") {
        (void)f.run("operation.move", Json{{"operation", "E"}, {"before", "B"}});
        CHECK(f.tree("Op 1") == "A [F1: E B C] D [F2] F");
    }
    SECTION("at an index it stays in its folder") {
        (void)f.run("operation.move", Json{{"operation", "B"}, {"index", 99}});
        CHECK(f.tree("Op 1") == "A [F1: C B] D [F2: E] F");
        (void)f.run("operation.move", Json{{"operation", "D"}, {"index", 0}});
        CHECK(f.tree("Op 1") == "D A [F1: C B] [F2: E] F");
    }
    SECTION("to another setup: at its top level, or into a folder there") {
        (void)f.run("operation.move", Json{{"operation", "B"}, {"setup", "Op 2"}, {"index", 0}});
        CHECK(f.tree("Op 2") == "B");
        CHECK_FALSE(f.doc.project().findOperation(f.setup("Op 2").operations[0].id)->folder);
        (void)f.run("folder.add", Json{{"setup", "Op 2"}, {"name", "There"}});
        (void)f.run("operation.move",
                    Json{{"operation", "C"}, {"setup", "Op 2"}, {"folder", "There"}});
        CHECK(f.tree("Op 2") == "B [There: C]");
        CHECK(f.tree("Op 1") == "A [F1] D [F2: E] F");
        CHECK(refused(f.doc, "operation.move",
                      Json{{"operation", "A"}, {"setup", "Op 2"}, {"folder", "F2"}})
                  .path() == "/folder");
    }
    SECTION("several moves are one undo step") {
        (void)cmd::runBatch(f.doc,
                            Json::array({Json{{"command", "operation.move"},
                                              {"args", {{"operation", "A"}, {"folder", "F2"}}}},
                                         Json{{"command", "operation.move"},
                                              {"args", {{"operation", "F"}, {"folder", "F2"}}}}}),
                            "Move 2 operations");
        CHECK(f.tree("Op 1") == "[F1: B C] D [F2: E A F]");
        (void)cmd::runAction(f.doc, "undo", Json::object());
        CHECK(f.tree("Op 1") == "A [F1: B C] D [F2: E] F");
    }
    CHECK(f.treeIsOrder("Op 1"));
    CHECK(f.treeIsOrder("Op 2"));
}

TEST_CASE("folders move with what is in them", "[document][commands][folders][organize]") {
    Program f;
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B", "C"}}});
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F2"}, {"operations", {"E"}}});
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "Empty"}});
    REQUIRE(f.tree("Op 1") == "A [F1: B C] D [F2: E] F [Empty]");

    SECTION("reordered") {
        (void)f.run("folder.move", Json{{"folder", "F2"}, {"before", "A"}});
        CHECK(f.tree("Op 1") == "[F2: E] A [F1: B C] D F [Empty]");
        (void)f.run("folder.move", Json{{"folder", "Empty"}, {"before", "D"}});
        CHECK(f.tree("Op 1") == "[F2: E] A [F1: B C] [Empty] D F");
        CHECK(f.doc.undoLabel() == "Move Empty");
    }
    SECTION("nested, and out again") {
        (void)f.run("folder.move", Json{{"folder", "F1"}, {"parent", "F2"}});
        CHECK(f.tree("Op 1") == "A D [F2: E [F1: B C]] F [Empty]");
        (void)f.run("folder.move", Json{{"folder", "F1"}, {"parent", ""}});
        CHECK(f.tree("Op 1") == "A D [F2: E] F [F1: B C] [Empty]");
        CHECK(refused(f.doc, "folder.move", Json{{"folder", "F2"}, {"parent", "F2"}}).path() ==
              "/parent");
    }
    SECTION("to another setup, as its operations would move") {
        const Json r = f.run("folder.move", Json{{"folder", "F1"}, {"setup", "Op 2"}});
        CHECK(r.at("setup") == "Op 2");
        CHECK(f.tree("Op 2") == "[F1: B C]");
        CHECK(f.tree("Op 1") == "A D [F2: E] F [Empty]");
        CHECK(f.setup("Op 1").folders.size() == 2);
        CHECK(f.doc.project().validate().empty());
    }
    CHECK(f.treeIsOrder("Op 1"));
}

TEST_CASE("a deleted folder takes its operations or leaves them where it was",
          "[document][commands][folders]") {
    Program f;
    (void)f.run("folder.add",
                Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B", "C", "D"}}});
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "Inner"}, {"operations", {"C"}}});
    REQUIRE(f.tree("Op 1") == "A [F1: B [Inner: C] D] E F");
    SECTION("keep") {
        CHECK(
            f.run("folder.remove", Json{{"folder", "F1"}, {"operations", "keep"}}).at("removed") ==
            "F1");
        CHECK(f.tree("Op 1") == "A B [Inner: C] D E F");
    }
    SECTION("delete") {
        const Json r = f.run("folder.remove", Json{{"folder", "F1"}, {"operations", "delete"}});
        CHECK(r.at("operations_removed") == 3);
        CHECK(f.tree("Op 1") == "A E F");
        CHECK(f.setup("Op 1").folders.empty());
        (void)cmd::runAction(f.doc, "undo", Json::object());
        CHECK(f.tree("Op 1") == "A [F1: B [Inner: C] D] E F");
    }
    CHECK(
        refused(f.doc, "folder.remove", Json{{"folder", "Nope"}, {"operations", "keep"}}).path() ==
        "/folder");
}

TEST_CASE("folders are renamed, duplicated and pasted with their operations",
          "[document][commands][folders]") {
    Program f;
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B", "C"}}});
    (void)f.run("folder.rename", Json{{"folder", "F1"}, {"name", "Bores"}});
    CHECK(f.tree("Op 1") == "A [Bores: B C] D E F");
    CHECK(refused(f.doc, "folder.rename", Json{{"folder", "Bores"}, {"name", " "}}).path() ==
          "/name");

    SECTION("duplicate: after it") {
        (void)f.run("folder.duplicate", Json{{"folder", "Bores"}});
        CHECK(f.tree("Op 1") == "A [Bores: B C] [Bores (copy): B (copy) C (copy)] D E F");
    }
    SECTION("paste: as the clipboard has a folder, into another setup") {
        const Setup& s = f.setup("Op 1");
        const std::string from = s.id.toString();
        Json ops = Json::array();
        for (const Operation& op : s.operations) {
            if (op.folder) {
                ops.push_back(operationToJson(op));
            }
        }
        const Json folders = setupToJson(s).at("folders");
        const Json r = f.run("operation.paste", Json{{"setup", "Op 2"},
                                                     {"from_setup", from},
                                                     {"operations", ops},
                                                     {"folders", folders}});
        CHECK(r.at("folders").size() == 1);
        CHECK(f.tree("Op 2") == "[Bores: B (copy) C (copy)]");
        // And into a folder, in front of one of its operations.
        (void)f.run("operation.paste", Json{{"setup", "Op 1"},
                                            {"from_setup", from},
                                            {"operations", ops},
                                            {"folders", folders},
                                            {"before", "C"}});
        CHECK(f.tree("Op 1") == "A [Bores: B [Bores: B (copy 2) C (copy 2)] C] D E F");
        CHECK(f.doc.project().validate().empty());
    }
}

TEST_CASE("a turned-off folder's operations are not posted; a folder posts alone",
          "[document][commands][folders][post]") {
    Program f;
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B", "C"}}});
    const Setup& s = f.setup("Op 1");
    const Uuid setupId = s.id;
    CancelToken cancel;
    NullProgress progress;
    const auto post = [&](const std::vector<Uuid>& only) {
        const PostOutput out = postSetup(
            f.doc, setupId, machineFor(f.doc.project(), f.setup("Op 1")), cancel, progress, only);
        INFO(fmt::format("{}", fmt::join(out.errors, "\n")));
        REQUIRE(out.errors.empty());
        return out.gcode;
    };
    // The folder, as its context menu's Post: exactly its operations.
    const std::string folder = post(folderOperations(s, s.folders.front().id));
    CHECK_THAT(folder, ContainsSubstring("(B)") && ContainsSubstring("(C)"));
    CHECK_FALSE(folder.find("(A)") != std::string::npos);
    CHECK_FALSE(folder.find("(D)") != std::string::npos);

    // Turned off, as the tree turns a folder off: each of its operations.
    Json batch = Json::array();
    for (const Uuid& id : folderOperations(f.setup("Op 1"), f.setup("Op 1").folders.front().id)) {
        batch.push_back(Json{{"command", "operation.set"},
                             {"args", {{"operation", id.toString()}, {"enabled", false}}}});
    }
    (void)cmd::runBatch(f.doc, batch, "Turn off F1");
    const std::string all = post({});
    CHECK_THAT(all, ContainsSubstring("(A)") && ContainsSubstring("(D)"));
    CHECK(all.find("(B)") == std::string::npos);
    CHECK(all.find("(C)") == std::string::npos);
}

TEST_CASE("a panel's change keeps the folders", "[document][commands][folders][change]") {
    Program f;
    (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B", "C"}}});
    cmd::applyChange(f.doc, "Rename C", [](Project& p) {
        for (Setup& s : p.setups) {
            for (Operation& op : s.operations) {
                if (op.name == "C") {
                    op.name = "C2";
                }
            }
        }
    });
    CHECK(f.tree("Op 1") == "A [F1: B C2] D E F");
    // A change that moves an operation into the folder, as the file form has it.
    cmd::applyChange(f.doc, "Into F1", [](Project& p) {
        Setup& s = p.setups.front();
        s.operations[3].folder = s.folders.front().id; // D
    });
    CHECK(f.tree("Op 1") == "A [F1: B C2 D] E F");
}

TEST_CASE("empty folders keep the places they are given", "[folders]") {
    Program prog;
    Document& doc = prog.doc;
    const auto add = [&](const char* name, const char* before) {
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", name}, {"before", before}});
    };

    SECTION("in front of another empty folder, whichever was added first") {
        add("E1", "A");
        add("E2", "A");
        (void)cmd::run(doc, "folder.move", Json{{"folder", "E1"}, {"before", "E2"}});
        CHECK(prog.tree("Op 1") == "[E1] [E2] A B C D E F");
    }

    SECTION("at an index") {
        (void)cmd::run(doc, "folder.add", Json{{"setup", "Op 1"}, {"name", "E"}});
        CHECK(prog.tree("Op 1") == "A B C D E F [E]");
        (void)cmd::run(doc, "folder.move", Json{{"folder", "E"}, {"index", 0}});
        CHECK(prog.tree("Op 1") == "[E] A B C D E F");
        (void)cmd::run(doc, "folder.move", Json{{"folder", "E"}, {"index", 2}});
        CHECK(prog.tree("Op 1") == "A B [E] C D E F");
    }

    SECTION("grouped, in the order they were shown") {
        add("E1", "A");
        add("E2", "E1");
        REQUIRE(prog.tree("Op 1") == "[E2] [E1] A B C D E F");
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", "G"}, {"folders", {"E1", "E2"}}});
        CHECK(prog.tree("Op 1") == "[G: [E2] [E1]] A B C D E F");
        // Grouping an empty folder, the folder after it and that folder's first operation.
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B", "C"}}});
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", "E3"}, {"before", "F1"}});
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"},
                            {"name", "H"},
                            {"folders", {"F1", "E3"}},
                            {"operations", {"B"}}});
        CHECK(prog.tree("Op 1") == "[G: [E2] [E1]] A [H: [E3] [F1: B C]] D E F");
        CHECK(prog.treeIsOrder("Op 1"));
    }

    SECTION("a duplicate keeps their order") {
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B"}}});
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", "E1"}, {"parent", "F1"}, {"before", "B"}});
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", "E2"}, {"parent", "F1"}, {"before", "E1"}});
        REQUIRE(prog.tree("Op 1") == "A [F1: [E2] [E1] B] C D E F");
        (void)cmd::run(doc, "folder.duplicate", Json{{"folder", "F1"}});
        CHECK(prog.tree("Op 1") == "A [F1: [E2] [E1] B] [F1 (copy): [E2] [E1] B (copy)] C D E F");
    }

    SECTION("deleting a folder and keeping what it held keeps what was in front of it") {
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"B"}}});
        add("E", "F1");
        REQUIRE(prog.tree("Op 1") == "A [E] [F1: B] C D E F");
        (void)cmd::run(doc, "folder.remove", Json{{"folder", "F1"}, {"operations", "keep"}});
        CHECK(prog.tree("Op 1") == "A [E] B C D E F");
    }

    SECTION("an operation and a folder with the same name are told apart by what is grouped") {
        add("D", "A");
        (void)cmd::run(doc, "folder.add",
                       Json{{"setup", "Op 1"}, {"name", "G"}, {"operations", {"D"}}});
        CHECK(prog.tree("Op 1") == "[D] A B C [G: D] E F");
    }
}

TEST_CASE("folders leave the toolpath keys as they are", "[document][folders][generate]") {
    Program f;
    // R, a rest-machining pocket at the end of Op 1, depends on every operation before it; Op 2
    // starts from the stock Op 1 leaves, so its operation G depends on Op 1 too.
    ::ocam::test::edit(f.doc).modify("rest and stock", [&](Project& p) {
        Setup* one = nullptr;
        Setup* two = nullptr;
        for (Setup& s : p.setups) {
            (s.name == "Op 1" ? one : two) = &s;
        }
        Operation r;
        r.name = "R";
        r.type = "pocket2d";
        r.toolId = one->operations.front().toolId;
        r.parameters = Json{{"rest_machining", true}};
        one->operations.push_back(r);
        two->stock.kind = StockKind::FromSetup;
        two->stock.sourceSetup = one->id;
        Operation g;
        g.name = "G";
        g.type = "facing";
        g.toolId = r.toolId;
        two->operations.push_back(g);
    });
    const auto keys = [&] {
        std::map<std::string, std::string> out;
        for (const Setup& s : f.doc.project().setups) {
            for (const Operation& op : s.operations) {
                out[op.name] = toolpathInputKey(f.doc, s, op);
            }
        }
        return out;
    };
    const auto before = keys();
    REQUIRE(before.size() == 8);

    SECTION("adding, renaming and nesting a folder: in its setup, and the setup taking its stock") {
        (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F1"}});
        CHECK(keys() == before);
        (void)f.run("folder.rename", Json{{"folder", "F1"}, {"name", "Bores"}});
        CHECK(keys() == before);
        (void)f.run("folder.add",
                    Json{{"setup", "Op 1"}, {"name", "Outer"}, {"folders", {"Bores"}}});
        REQUIRE(f.tree("Op 1") == "A B C D E F R [Outer: [Bores]]");
        CHECK(keys() == before);
        (void)f.run("folder.add",
                    Json{{"setup", "Op 2"}, {"name", "There"}, {"operations", {"G"}}});
        CHECK(keys() == before);
    }
    SECTION("into a folder in the same place: no key changes, the rest operation's neither") {
        (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"A"}}});
        (void)f.run("operation.move", Json{{"operation", "B"}, {"folder", "F1"}});
        REQUIRE(f.tree("Op 1") == "[F1: A B] C D E F R");
        CHECK(keys() == before);
        (void)f.run("operation.move", Json{{"operation", "B"}, {"before", "C"}});
        REQUIRE(f.tree("Op 1") == "[F1: A] B C D E F R");
        CHECK(keys() == before);
    }
    SECTION("into a folder in another place: the order changes the rest operation's key") {
        (void)f.run("folder.add", Json{{"setup", "Op 1"}, {"name", "F1"}, {"operations", {"E"}}});
        CHECK(keys() == before);
        (void)f.run("operation.move", Json{{"operation", "A"}, {"folder", "F1"}});
        REQUIRE(f.tree("Op 1") == "B C D [F1: E A] F R");
        const auto after = keys();
        CHECK(after.at("R") != before.at("R"));
        CHECK(after.at("A") == before.at("A"));
    }
}
