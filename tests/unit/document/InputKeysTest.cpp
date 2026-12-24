// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the cache keys leave out (#239): names, comments, where a tool is bought or a model came
// from and the folders change nothing generated or simulated, so the toolpath keys, the stock
// keys and the simulation keys stay as they are; what is cut or simulated still changes them.

#include "InputKeys.hpp"

#include "DocumentProbe.hpp"
#include "TestProject.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/machine/Machine.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace ocam;
using namespace ocam::document;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);

/// block_pocket.step in two setups, the second's stock the first's: in the first a facing and a
/// rest-machining pocket after it (which depends on the facing), in the second a facing. One end
/// mill in a holder.
struct TwoSetups {
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    Uuid model;
    Uuid first;
    Uuid second;
    Uuid tool;
    Uuid holder;
    Uuid face;
    Uuid rest;

    TwoSetups() {
        model = test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
        first = test::edit(doc).addSetup(model);
        second = test::edit(doc).addSetup(model);
        tooling::Holder h;
        h.name = "ER20 collet chuck";
        h.vendor = "Maker";
        h.partNumber = "ER20-100";
        h.profile = geom2d::Polyline::fromPoints(
            {{0.0, 0.0}, {12.0, 0.0}, {12.0, 40.0}, {0.0, 40.0}}, false);
        holder = h.id;
        tooling::Tool t = testing::withPreset(tooling::makeFlatEndMill(3, 6.0, 15.0, 50.0));
        t.name = "6 mm end mill";
        t.vendor = "Maker";
        t.partNumber = "EM-6";
        t.holderId = holder;
        t.stickout = 30.0;
        tool = t.id;
        test::edit(doc).modify("tools and operations", [&](Project& p) {
            p.tools.holders.push_back(h);
            p.tools.tools.push_back(t);
            REQUIRE(p.findSetup(second)->stock.kind == StockKind::FromSetup);
            for (Setup& s : p.setups) {
                Operation op;
                op.name = "Face";
                op.type = "facing";
                op.toolId = t.id;
                op.presetId = t.presets.front().id;
                s.operations.push_back(op);
                if (s.id == first) {
                    face = op.id;
                    Operation pocket = op;
                    pocket.id = Uuid::generate();
                    pocket.name = "Rest";
                    pocket.type = "pocket2d";
                    pocket.parameters = Json{{"rest_machining", true}};
                    s.operations.push_back(pocket);
                    rest = pocket.id;
                }
            }
        });
    }

    const Setup& setup(const Uuid& id) const { return *doc.project().findSetup(id); }

    /// Every key: each operation's toolpath key, each setup's stock keys and simulation key.
    std::map<std::string, std::string> keys() const {
        std::map<std::string, std::string> out;
        int n = 0;
        for (const Setup& s : doc.project().setups) {
            const std::string at = "setup " + std::to_string(++n);
            for (std::size_t k = 0; k < s.operations.size(); ++k) {
                out[at + " toolpath " + std::to_string(k)] =
                    toolpathInputKey(doc, s, s.operations[k]);
            }
            const std::vector<std::string> stock = stockInputKeys(doc, s);
            for (std::size_t k = 0; k < stock.size(); ++k) {
                out[at + " stock " + std::to_string(k)] = stock[k];
            }
            out[at + " simulation"] = simulationInputKey(doc, s);
        }
        return out;
    }
};

tooling::Holder& holderIn(Project& p, const Uuid& id) {
    for (tooling::Holder& h : p.tools.holders) {
        if (h.id == id) {
            return h;
        }
    }
    FAIL("no holder " << id.toString());
    return p.tools.holders.front();
}

struct Edit {
    std::string label;
    std::function<void(Project&)> change;
};

} // namespace

TEST_CASE("names, comments and folders leave every key as it is (#239)", "[document][keys]") {
    TwoSetups f;
    const auto before = f.keys();
    REQUIRE(before.size() == 10); // 3 toolpaths, 3 + 2 stocks, 2 simulations
    const std::vector<Edit> kept = {
        {"setup name",
         [&](Project& p) {
             p.findSetup(f.first)->name = "Front side";
         }},
        {"later setup name",
         [&](Project& p) {
             p.findSetup(f.second)->name = "Back side";
         }},
        {"operation name",
         [&](Project& p) {
             p.findOperation(f.face)->name = "Skim";
         }},
        {"rest operation name",
         [&](Project& p) {
             p.findOperation(f.rest)->name = "Clean up";
         }},
        {"operation comment",
         [&](Project& p) {
             p.findOperation(f.face)->comment = "check Z";
         }},
        {"model name and source",
         [&](Project& p) {
             p.models.front().name = "Bracket";
             p.models.front().sourcePath = "C:/elsewhere/bracket.step";
         }},
        {"tool name, comment, vendor and part numbers",
         [&](Project& p) {
             tooling::Tool& t = *p.tools.findTool(f.tool);
             t.name = "Roughing mill";
             t.comment = "the new one";
             t.vendor = "Other maker";
             t.partNumber = "X-6";
             t.productUrl = "https://example.com/x-6";
             t.insertPartNumber = "INS";
             t.insertUrl = "https://example.com/ins";
         }},
        {"preset name",
         [&](Project& p) {
             p.tools.findTool(f.tool)->presets[0].name = "Alu";
         }},
        {"tool library folder",
         [&](Project& p) {
             p.tools.findTool(f.tool)->folder = "Mills";
             p.tools.folders = {"Mills"};
         }},
        {"holder name, comment, vendor and part number",
         [&](Project& p) {
             tooling::Holder& h = holderIn(p, f.holder);
             h.name = "Shrink fit";
             h.comment = "short";
             h.vendor = "Other maker";
             h.partNumber = "SF-6";
         }},
        {"folders",
         [&](Project& p) {
             OperationFolder folder;
             folder.name = "Roughing";
             p.findSetup(f.first)->folders.push_back(folder);
             p.findOperation(f.face)->folder = folder.id;
         }},
        {"project name and notes",
         [&](Project& p) {
             p.name = "Bracket job";
             p.notes = "for the second batch";
         }},
    };
    for (const Edit& e : kept) {
        INFO(e.label);
        test::edit(f.doc).modify(e.label, e.change);
        CHECK(f.keys() == before);
    }
}

TEST_CASE("what is cut or simulated still changes the keys (#239)", "[document][keys]") {
    TwoSetups f;
    const auto before = f.keys();
    const auto changed = [&](const std::map<std::string, std::string>& now) {
        std::vector<std::string> out;
        for (const auto& [what, key] : now) {
            if (before.at(what) != key) {
                out.push_back(what);
            }
        }
        return out;
    };
    using Names = std::vector<std::string>;

    SECTION(
        "a parameter of the facing: every key after it, the second setup's facing on its stock") {
        test::edit(f.doc).modify("step down", [&](Project& p) {
            p.findOperation(f.face)->presetOverrides = testing::stepDown(0.5);
        });
        CHECK(changed(f.keys()) == Names{"setup 1 simulation", "setup 1 stock 1", "setup 1 stock 2",
                                         "setup 1 toolpath 0", "setup 1 toolpath 1",
                                         "setup 2 simulation", "setup 2 stock 0", "setup 2 stock 1",
                                         "setup 2 toolpath 0"});
    }
    SECTION("the stock: every key") {
        test::edit(f.doc).modify("wider",
                                 [&](Project& p) { p.findSetup(f.first)->stock.offsetSide = 5.0; });
        CHECK(changed(f.keys()).size() == before.size());
    }
    SECTION("the tool's diameter: every key but the first setup's initial stock") {
        test::edit(f.doc).modify(
            "diameter", [&](Project& p) { p.tools.findTool(f.tool)->mill.diameter = 8.0; });
        CHECK(changed(f.keys()).size() == before.size() - 1);
        CHECK(f.keys().at("setup 1 stock 0") == before.at("setup 1 stock 0"));
    }
    SECTION("the holder's shape: every key but the first setup's initial stock") {
        test::edit(f.doc).modify("holder", [&](Project& p) {
            holderIn(p, f.holder).profile = geom2d::Polyline::fromPoints(
                {{0.0, 0.0}, {20.0, 0.0}, {20.0, 40.0}, {0.0, 40.0}}, false);
        });
        CHECK(changed(f.keys()).size() == before.size() - 1);
        CHECK(f.keys().at("setup 1 stock 0") == before.at("setup 1 stock 0"));
    }
    SECTION("the second setup's WCS: its keys only") {
        test::edit(f.doc).modify("offset", [&](Project& p) {
            Setup& s = *p.findSetup(f.second);
            s.wcs.xAxis = Vec3::UnitY();
            s.orientation.reset();
        });
        CHECK(changed(f.keys()) == Names{"setup 2 simulation", "setup 2 stock 0", "setup 2 stock 1",
                                         "setup 2 toolpath 0"});
    }
    SECTION("the order of the operations: the rest pocket's and the stocks after them") {
        test::edit(f.doc).modify("order", [&](Project& p) {
            auto& ops = p.findSetup(f.first)->operations;
            std::swap(ops[0], ops[1]);
        });
        const Names now = changed(f.keys());
        CHECK(std::find(now.begin(), now.end(), "setup 1 toolpath 0") != now.end());
        CHECK(std::find(now.begin(), now.end(), "setup 1 stock 2") != now.end());
        CHECK(std::find(now.begin(), now.end(), "setup 2 stock 0") != now.end());
    }
}

TEST_CASE("the post and its options leave every key as it is (#316)", "[document][keys]") {
    TwoSetups f;
    const auto before = f.keys();
    const std::vector<Edit> kept = {
        {"the first setup's post",
         [&](Project& p) {
             p.findSetup(f.first)->post = PostChoice{"masso-g3-mill", false};
         }},
        {"its program options",
         [&](Project& p) {
             p.findSetup(f.first)->postOptions["program"] =
                 Json{{"lineNumbers", true}, {"units", "inch"}};
         }},
        {"an operation's post options",
         [&](Project& p) {
             p.findSetup(f.first)->postOptions["operations"][f.face.toString()] =
                 Json{{"coolant", "flood"}};
         }},
        {"the later setup's post and options",
         [&](Project& p) {
             Setup& s = *p.findSetup(f.second);
             s.post = PostChoice{"haas-classic-mill", false};
             s.postOptions = Json{{"program", {{"lineNumbers", true}}}};
         }},
    };
    for (const Edit& e : kept) {
        INFO(e.label);
        test::edit(f.doc).modify(e.label, e.change);
        CHECK(f.keys() == before);
    }
    // What is cut still changes them.
    test::edit(f.doc).modify("wider",
                             [&](Project& p) { p.findSetup(f.first)->stock.offsetSide = 5.0; });
    const auto wider = f.keys();
    for (const auto& [what, key] : before) {
        INFO(what);
        CHECK(wider.at(what) != key);
    }
}

TEST_CASE("a kept simulation takes the names the project has now (#239)", "[document][keys]") {
    TwoSetups f;
    auto sim = std::make_shared<SetupSimulation>();
    sim->setupId = f.first;
    for (const Operation& op : f.setup(f.first).operations) {
        OperationSimulation os;
        os.operationId = op.id;
        os.name = op.name;
        sim->operations.push_back(os);
    }
    std::shared_ptr<const SetupSimulation> kept = sim;
    CHECK(withCurrentNames(f.doc, kept) == kept); // the same names: the same simulation

    test::edit(f.doc).modify("rename", [&](Project& p) {
        p.findOperation(f.face)->name = "Skim";
        p.findOperation(f.rest)->name = "Clean up";
    });
    const auto renamed = withCurrentNames(f.doc, kept);
    REQUIRE(renamed != kept);
    CHECK(renamed->operations[0].name == "Skim");
    CHECK(renamed->operations[1].name == "Clean up");
    CHECK(kept->operations[0].name == "Face"); // the kept one as it was
}

TEST_CASE("the machine's coolants change the keys of what works on the stock earlier operations "
          "cut",
          "[document][keys][lathe]") {
    // A cut whose coolant the machine no longer has is refused, and left out of the stock the
    // later operations of a lathe work on: their kept toolpaths must not be served.
    Document doc = Document::open(kFixtures / "grooved_project.ocam");
    test::edit(doc).modify("the machine in the project", [&](Project& p) {
        const machine::Machine* builtin = machine::builtinMachine(p.setups.front().machine);
        REQUIRE(builtin);
        REQUIRE(builtin->coolants.contains(tooling::Coolant::Flood));
        p.machines.push_back(*builtin);
    });
    const Setup& setup = doc.project().setups.front();
    REQUIRE(setup.operations.size() > 1);
    const Operation& finish = setup.operations[1]; // after the facing
    const std::string before = toolpathInputKey(doc, setup, finish);
    test::edit(doc).modify("no flood", [&](Project& p) {
        p.machines.front().coolants.erase(tooling::Coolant::Flood);
    });
    CHECK(toolpathInputKey(doc, doc.project().setups.front(),
                           doc.project().setups.front().operations[1]) != before);
}

TEST_CASE("the machine's rapid rate counts for the strategies that plan travel by it (#542)",
          "[document][keys][parallel]") {
    TwoSetups f;
    machine::Machine mill = machine::genericMill3();
    mill.id = "the-machine";
    test::edit(f.doc).modify("machine", [&](Project& p) {
        p.machines.push_back(mill);
        for (Setup& s : p.setups) {
            s.machine = mill.id;
        }
    });
    const auto keyOf = [&](const char* type) {
        test::edit(f.doc).modify("type", [&](Project& p) { p.findOperation(f.face)->type = type; });
        return toolpathInputKey(f.doc, f.setup(f.first), *f.doc.project().findOperation(f.face));
    };
    const std::string parallel = keyOf("parallel3d");
    const std::string rough = keyOf("zlevel_rough");
    const std::string facing = keyOf("facing");
    test::edit(f.doc).modify("rapid", [](Project& p) { p.machines.back().rapidRate *= 2.0; });
    CHECK(keyOf("parallel3d") != parallel);
    CHECK(keyOf("zlevel_rough") != rough);
    CHECK(keyOf("facing") == facing);

    // Rest machining works on the stock those operations left, in its setup or an earlier one.
    Uuid later;
    test::edit(f.doc).modify("rest in the second setup", [&](Project& p) {
        Operation op = *p.findOperation(f.rest);
        op.id = Uuid::generate();
        later = op.id;
        p.findSetup(f.second)->operations.push_back(op);
    });
    for (const char* type : {"parallel3d", "zlevel_rough", "facing"}) {
        CAPTURE(type);
        const bool byTravel = std::string_view(type) != "facing";
        keyOf(type);
        const auto keys = [&] {
            const Setup& second = f.setup(f.second);
            return std::vector<std::string>{
                toolpathInputKey(f.doc, f.setup(f.first), *f.doc.project().findOperation(f.rest)),
                toolpathInputKey(f.doc, second, *f.doc.project().findOperation(later)),
                toolpathInputKey(f.doc, second, second.operations.front())};
        };
        const auto was = keys();
        test::edit(f.doc).modify("rapid", [](Project& p) { p.machines.back().rapidRate *= 2.0; });
        const auto now = keys();
        CHECK((now[0] != was[0]) == byTravel);
        CHECK((now[1] != was[1]) == byTravel);
        CHECK(now[2] == was[2]); // a facing takes no account of what was cut before
    }
}

TEST_CASE("a new version of a file format changes no key of a saved project",
          "[document][keys][workholding][legacy]") {
    // Saved by a build of project version 9 and workholding version 5, before parallels (never
    // regenerate them). What the keys say of such a project is what that build wrote. Where this
    // fails, a format says something new for a project that does not use it, and every project
    // saved before opens with its toolpaths out of date: write it only where it is used.
    const std::string name =
        GENERATE("vise.ocam", "chuck.ocam", "dovetail.ocam", "turned_stock.ocam");
    CAPTURE(name);
    const std::filesystem::path file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/project-v9" / name;
    const Json written = parseJson(readArchive(readFileBytes(file), name).projectJson, name);
    REQUIRE(written.at("version") == 9);
    CHECK(written.contains("workholdings") == (name != "turned_stock.ocam"));
    Project opened = Document::open(file).project();
    for (Setup& s : opened.setups) {
        s.workedOut.reset(); // leaveOutOfKey does: it is the stock that build worked out
    }
    CHECK(keyText(opened) == dumpJson(written));
}

TEST_CASE("the keys say the format versions they always have", "[document][keys]") {
    const auto withVersion = [](Json j, int version) {
        j["version"] = version;
        return j;
    };
    const machine::Machine machine = *machine::builtinMachines().front();
    CHECK(Json::parse(keyText(machine)) == withVersion(machine::toJson(machine), 20));
    const TwoSetups f;
    const tooling::ToolLibrary& tools = f.doc.project().tools;
    CHECK(Json::parse(keyText(tools)) == withVersion(tooling::toJson(tools), 7));

    Project p = f.doc.project();
    p.machines = {machine};
    p.fittings = {LatheFitting{}};
    p.workholdings = {WorkholdingTemplate{}};
    const Json key = Json::parse(keyText(p));
    CHECK(key.at("version") == 9);
    CHECK(key.at("tools").at("version") == 7);
    CHECK(key.at("machines").at(0).at("version") == 20);
    CHECK(key.at("fittings").at(0).at("version") == 3);
    CHECK(key.at("workholdings").at(0).at("version") == 5);
}
