// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Milling with the control's cutter compensation, simulated as the control cuts it (DL-0136).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/sim/Compare.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <regex>
#include <sstream>
#include <string>

using namespace ocam;
using namespace ocam::document;
using Catch::Approx;

namespace {

using namespace fixtures::block_pocket;

/// The block with its pocket: faced, pocketed, the pocket's wall and the outside finished with a
/// 6 mm end mill.
struct Block {
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    Uuid modelId;
    Uuid setupId;
    Uuid outside;
    Uuid wall;

    Block() {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        const tooling::Tool tool =
            testing::withPreset(tooling::makeFlatEndMill(1, 6.0, 35.0, 50.0));
        ::ocam::test::edit(doc).modify("setup", [&](Project& p) {
            p.tools.tools.push_back(tool);
            const ShapeRef floor = faceAt(kHeight - kPocketDepth);
            add(p, "facing", {}, Json::object(), 0.0);
            add(p, "pocket2d", {floor},
                Json{{"multiple_step_downs", true},
                     {"stock_to_leave_xy", 0.5},
                     {"stock_to_leave_z", 0.0}},
                5.0);
            wall = add(p, "contour2d", {floor}, Json::object(), 0.0);
            outside = add(p, "contour2d", {faceAt(0.0)}, Json{{"multiple_step_downs", true}}, 10.0);
        });
    }

    ShapeRef faceAt(double height) const {
        const cad::Model& model = *doc.model(modelId);
        for (const auto& f : cad::findPlanarFaces(model)) {
            if (std::abs(f.height - height) < 1e-6) {
                return {modelId, cad::SubShapeType::Face, f.face,
                        cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
            }
        }
        FAIL("no face at " << height);
        return {};
    }

    Uuid add(Project& p, const std::string& type, std::vector<ShapeRef> geometry, Json params,
             double ap) {
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = p.tools.tools.front().id;
        op.presetId = p.tools.tools.front().presets.front().id;
        op.geometry = std::move(geometry);
        op.parameters = std::move(params);
        if (ap > 0.0) {
            op.presetOverrides = testing::stepDown(ap);
        }
        p.findSetup(setupId)->operations.push_back(op);
        return op.id;
    }

    void set(const std::string& key, const Json& value) {
        ::ocam::test::edit(doc).modify("set", [&](Project& p) {
            for (const Uuid& id : {wall, outside}) {
                p.findOperation(id)->parameters[key] = value;
            }
        });
    }

    SetupSimulation simulate() {
        SimulationOptions options;
        options.resolution = 0.2;
        SetupSimulation sim = simulateSetup(doc, setupId, options, cancel, progress);
        for (const auto& op : sim.operations) {
            INFO(op.name << ": " << op.error);
            REQUIRE(op.error.empty());
            CHECK(op.rotary.angles.size() == op.toolpath.moves.size());
        }
        REQUIRE(sim.comparison);
        return sim;
    }
};

} // namespace

TEST_CASE("a contour compensated in the control simulates as the control cuts it",
          "[document][simulate][compensation]") {
    Block b;
    b.set("lead_length", 4.0);
    b.set("vertical_lead_in", 0.0);
    b.set("vertical_lead_out", 0.0);
    for (const char* direction : {"climb", "conventional"}) {
        INFO(direction);
        b.set("direction", direction);
        b.set("compensation", "computer");
        const SetupSimulation computer = b.simulate();
        b.set("compensation", "control");
        const SetupSimulation control = b.simulate();
        // The program is the wall itself; the tool's centre keeps its radius off it.
        const auto program =
            generateToolpath(b.doc, *b.doc.project().findSetup(b.setupId),
                             *b.doc.project().findOperation(b.wall), b.cancel, b.progress);
        CHECK(program.compensation != toolpath::Compensation::None);
        CHECK(control.operations[2].toolpath.compensation == toolpath::Compensation::None);
        CHECK_FALSE(control.comparison->hasGouges());
        CHECK(control.comparison->maxExcess == Approx(computer.comparison->maxExcess).margin(0.05));
        CHECK(control.finalStock().volume() ==
              Approx(computer.finalStock().volume()).epsilon(0.001));
        for (const auto& op : control.operations) {
            CHECK(op.collisions.empty());
        }
    }
}

TEST_CASE("a compensated contour without a lead line gouges in the simulation as on the machine",
          "[document][simulate][compensation]") {
    // The lead-in arc brings the centre on to the wall before G41 comes on along it.
    Block b;
    b.set("compensation", "control");
    b.set("lead_length", 0.0);
    const SetupSimulation sim = b.simulate();
    for (const std::size_t k : {2, 3}) {
        const auto& warnings = sim.operations[k].toolpath.warnings;
        CHECK(std::any_of(warnings.begin(), warnings.end(), [](const std::string& w) {
            return w.find("Lead line length is 0") != std::string::npos;
        }));
    }
    CHECK(sim.comparison->hasGouges());
    // At the leads only: far less than the tool's radius all the way round.
    const double allRound = 2.0 * (kLength + kWidth) * 3.0 * kHeight;
    CHECK(sim.comparison->gougeVolume > 0.01 * allRound);
    CHECK(sim.comparison->gougeVolume < 0.5 * allRound);
}

TEST_CASE("rest machining starts from the stock the control's compensation leaves",
          "[document][simulate][compensation][rest]") {
    Block b;
    b.set("lead_length", 4.0);
    const auto stockAfterContours = [&] {
        Uuid last;
        ::ocam::test::edit(b.doc).modify("rest", [&](Project& p) {
            last = b.add(p, "contour2d", {b.faceAt(0.0)}, Json::object(), 0.0);
        });
        const double volume =
            stockBeforeOperation(b.doc, *b.doc.project().findSetup(b.setupId), last, 0.2, b.cancel,
                                 b.progress, Transform3::Identity())
                .stock.volume();
        ::ocam::test::edit(b.doc).modify(
            "remove", [&](Project& p) { p.findSetup(b.setupId)->operations.pop_back(); });
        return volume;
    };
    const double computer = stockAfterContours();
    b.set("compensation", "control");
    CHECK(stockAfterContours() == Approx(computer).epsilon(0.002));
}

TEST_CASE("the next setup's stock is the one the control's compensation leaves",
          "[document][simulate][compensation][setups]") {
    Block b;
    b.set("lead_length", 4.0);
    const Uuid second = ::ocam::test::edit(b.doc).addSetup(b.modelId);
    ::ocam::test::edit(b.doc).modify("second", [&](Project& p) {
        p.findSetup(second)->stock.kind = StockKind::FromSetup;
        p.findSetup(second)->stock.sourceSetup = b.setupId;
    });
    SimulationOptions options;
    options.resolution = 0.2;
    const double computer =
        simulateSetup(b.doc, second, options, b.cancel, b.progress).initialStock.volume();
    b.set("compensation", "control");
    CHECK(simulateSetup(b.doc, second, options, b.cancel, b.progress).initialStock.volume() ==
          Approx(computer).epsilon(0.002));
}

TEST_CASE("wear compensation simulates as the computer's, with no wear",
          "[document][simulate][compensation]") {
    Block b;
    b.set("lead_length", 4.0);
    b.set("vertical_lead_in", 0.0);
    b.set("vertical_lead_out", 0.0);
    const SetupSimulation computer = b.simulate();
    CHECK_FALSE(computer.comparison->hasGouges());
    for (const char* mode : {"wear", "inverse_wear"}) {
        INFO(mode);
        b.set("compensation", mode);
        const SetupSimulation wear = b.simulate();
        for (const std::size_t op : {2u, 3u}) {
            CHECK(wear.operations[op].toolpath.moves == computer.operations[op].toolpath.moves);
        }
        CHECK(wear.finalStock().volume() == computer.finalStock().volume());
        CHECK_FALSE(wear.comparison->hasGouges());
    }
}

TEST_CASE("every mill post writes each compensation choice's G41/G42, D and G40",
          "[document][post][builtin][compensation]") {
    Block b;
    b.set("lead_length", 4.0);
    b.set("vertical_lead_in", 0.0);
    b.set("vertical_lead_out", 0.0);
    // Only the contours: the pocket's wall (inside) and the outside, one level each.
    ::ocam::test::edit(b.doc).modify("contours only", [&](Project& p) {
        p.findSetup(b.setupId)->operations[0].enabled = false;
        p.findSetup(b.setupId)->operations[1].enabled = false;
        p.findOperation(b.outside)->parameters["multiple_step_downs"] = false;
    });
    const machine::Machine& machine =
        machineFor(b.doc.project(), *b.doc.project().findSetup(b.setupId));
    const std::regex on(R"((G4[12])( D1| D01)?\b)");
    // The compensation's words, and the time of posting.
    const std::regex words(R"(G4[012]( D\d+)? ?|\d{4}-\d\d-\d\dT[\d:]+Z)");
    for (const char* id :
         {"haas-classic-mill", "fanuc-generic-mill", "centroid-cnc12-mill", "masso-g3-mill"}) {
        const bool masso = std::string(id) == "masso-g3-mill";
        const post::PostScript& script = post::builtinPost(id);
        const auto posted = [&](const char* mode) {
            b.set("compensation", mode);
            const Json options = masso ? Json{{"cutterCompensation", true}} : Json::object();
            const PostOutput out = postSetup(b.doc, b.setupId, machine, script, b.cancel,
                                             b.progress, Json{{"program", options}});
            CAPTURE(out.gcode);
            REQUIRE(out.ok());
            return out.gcode;
        };
        for (const bool climb : {true, false}) {
            INFO(id << (climb ? ", climb" : ", conventional"));
            b.set("direction", climb ? "climb" : "conventional");
            const std::string computer = posted("computer");
            CHECK_FALSE(std::regex_search(computer, std::regex("G4[12]")));
            for (const char* mode : {"wear", "inverse_wear", "control"}) {
                INFO(mode);
                const std::string code = posted(mode);
                const bool left = climb != (std::string(mode) == "inverse_wear");
                std::size_t count = 0;
                for (std::sregex_iterator it(code.begin(), code.end(), on), end; it != end; ++it) {
                    ++count;
                    CHECK((*it)[1].str() == (left ? "G41" : "G42"));
                    // MASSO takes no D: its tool table's diameter.
                    CHECK((*it)[2].matched == !masso);
                    const std::size_t at = static_cast<std::size_t>(it->position());
                    CHECK(code.find("G40", at) != std::string::npos);
                    CHECK(code.find("G40", at) <
                          code.find("G4" + std::string(left ? "1" : "2"), at + 3));
                }
                CHECK(count == 2); // the pocket's wall and the outside
                if (std::string(mode) != "control" && !masso) {
                    // The same program but for the compensation's words.
                    const auto plain = [&](const std::string& text) {
                        return std::regex_replace(text, words, "");
                    };
                    CHECK(plain(code) == plain(computer));
                }
            }
        }
    }
}

TEST_CASE("posting warns when one tool number is used with two compensation choices",
          "[document][post][compensation]") {
    Block b;
    b.set("lead_length", 4.0);
    const machine::Machine& machine =
        machineFor(b.doc.project(), *b.doc.project().findSetup(b.setupId));
    const auto choose = [&](const Uuid& id, const char* mode) {
        ::ocam::test::edit(b.doc).modify(
            "mode", [&](Project& p) { p.findOperation(id)->parameters["compensation"] = mode; });
    };
    const auto post = [&] {
        PostOutput out = postSetup(b.doc, b.setupId, machine,
                                   post::builtinPost("haas-classic-mill"), b.cancel, b.progress);
        REQUIRE(out.ok());
        return out;
    };
    const auto clash = [&](const char* wall, const char* outside) -> std::string {
        choose(b.wall, wall);
        choose(b.outside, outside);
        const PostOutput out = post();
        std::string found;
        for (const std::string& w : out.warnings) {
            found += w.starts_with("T1: ") ? w : "";
        }
        return found;
    };
    CHECK(clash("wear", "control") ==
          "T1: Wear and In control (G41/G42) need different offsets at the control");
    CHECK(clash("control", "inverse_wear") ==
          "T1: Inverse wear and In control (G41/G42) need different offsets at the control");
    CHECK(clash("inverse_wear", "wear") ==
          "T1: Wear and Inverse wear need different offsets at the control");
    for (const char* mode : {"computer", "wear", "inverse_wear", "control"}) {
        INFO(mode);
        CHECK(clash(mode, mode).empty());
        CHECK(clash("computer", mode).empty());
    }
    // Under a tool number each there is nothing to say, and the moves are the same.
    choose(b.outside, "control");
    choose(b.wall, "wear");
    ::ocam::test::edit(b.doc).modify("second number", [&](Project& p) {
        tooling::Tool second = p.tools.tools.front();
        second.id = Uuid::generate();
        second.number = 2;
        p.tools.tools.push_back(second);
        p.findOperation(b.outside)->toolId = second.id;
    });
    for (const std::string& w : post().warnings) {
        CHECK(w.find("different offsets") == std::string::npos);
    }
}

TEST_CASE("wear compensation follows the computer's path with no lead arc too",
          "[document][compensation]") {
    Block b;
    b.set("lead_length", 6.0);
    b.set("lead_radius", 0.0);
    b.set("vertical_lead_in", 0.0);
    b.set("vertical_lead_out", 0.0);
    const auto moves = [&](const Uuid& id, const char* mode) {
        b.set("compensation", mode);
        return generateToolpath(b.doc, *b.doc.project().findSetup(b.setupId),
                                *b.doc.project().findOperation(id), b.cancel, b.progress)
            .moves;
    };
    for (const Uuid& id : {b.wall, b.outside}) {
        const auto computer = moves(id, "computer");
        // The lead line apart, which the control needs (DL-0142).
        const auto cuts = [](const std::vector<toolpath::Move>& all) {
            std::vector<Vec3> ends;
            for (const toolpath::Move& m : all) {
                if (m.feedClass == toolpath::FeedClass::Cut) {
                    ends.push_back(m.end);
                }
            }
            return ends;
        };
        const auto wear = moves(id, "wear");
        CHECK(cuts(wear) == cuts(computer));
        CHECK(moves(id, "inverse_wear") == wear);
    }
}

TEST_CASE("every mill post puts G41/G42 and G40 on the straight lead lines",
          "[document][post][builtin][compensation]") {
    Block b;
    b.set("lead_length", 6.0);
    ::ocam::test::edit(b.doc).modify("contours only", [&](Project& p) {
        p.findSetup(b.setupId)->operations[0].enabled = false;
        p.findSetup(b.setupId)->operations[1].enabled = false;
    });
    const machine::Machine& machine =
        machineFor(b.doc.project(), *b.doc.project().findSetup(b.setupId));
    for (const char* id :
         {"haas-classic-mill", "fanuc-generic-mill", "centroid-cnc12-mill", "masso-g3-mill"}) {
        const bool masso = std::string(id) == "masso-g3-mill";
        for (const char* mode : {"wear", "inverse_wear", "control"}) {
            for (const bool smoothing : {true, false}) {
                for (const double vertical : {3.0, 0.0}) {
                    INFO(id << " " << mode << (smoothing ? "" : ", no smoothing") << ", "
                            << vertical);
                    b.set("compensation", mode);
                    b.set("smoothing", smoothing);
                    b.set("vertical_lead_in", vertical);
                    b.set("vertical_lead_out", vertical);
                    const Json options =
                        masso ? Json{{"cutterCompensation", true}} : Json::object();
                    const PostOutput out =
                        postSetup(b.doc, b.setupId, machine, post::builtinPost(id), b.cancel,
                                  b.progress, Json{{"program", options}});
                    CAPTURE(out.gcode, out.warnings);
                    REQUIRE(out.ok());
                    // The arcs in the vertical plane come before G17 and G41, and after G40.
                    int plane = 17;
                    bool on = false;
                    int ons = 0;
                    std::istringstream lines(out.gcode);
                    for (std::string line; std::getline(lines, line);) {
                        INFO(line);
                        if (line.find("G49") != std::string::npos ||
                            line.find("G80") != std::string::npos) {
                            continue; // the safe start
                        }
                        for (const int p : {17, 18, 19}) {
                            if (line.find("G" + std::to_string(p)) != std::string::npos) {
                                plane = p;
                            }
                        }
                        const bool start = line.find("G41") != std::string::npos ||
                                           line.find("G42") != std::string::npos;
                        const bool stop = ons > 0 && line.find("G40") != std::string::npos;
                        const std::regex arc(R"(G0?[23](?!\d))");
                        if (start || stop) {
                            CHECK(plane == 17);
                            CHECK(line.find_first_of("XY") != std::string::npos);
                            CHECK(line.find('Z') == std::string::npos);
                            CHECK_FALSE(std::regex_search(line, arc));
                            CHECK(on == stop);
                            on = start;
                            ons += start ? 1 : 0;
                        } else if (on) {
                            CHECK(line.find('Z') == std::string::npos);
                            CHECK(plane == 17);
                        }
                    }
                    CHECK_FALSE(on);
                    CHECK(ons >= 2);
                }
            }
        }
    }
}

TEST_CASE("G40 goes with the retract where the lead-out line has no room for it",
          "[document][post][builtin][compensation]") {
    // The lead-out line runs 2.2 mm from the pocket's side wall: nearer than the tool's radius.
    Block b;
    b.set("compensation", "control");
    b.set("lead_length", 6.0);
    ::ocam::test::edit(b.doc).modify("start beside the corner", [&](Project& p) {
        ShapeRef start{b.modelId, cad::SubShapeType::Vertex, 1, {}};
        start.signature.centroid =
            Vec3(kPocketX + kPocketLength - 5.5, kPocketY, kHeight - kPocketDepth);
        p.findOperation(b.wall)->startPoint = start;
    });
    ::ocam::test::edit(b.doc).modify("the pocket's wall only", [&](Project& p) {
        for (Operation& op : p.findSetup(b.setupId)->operations) {
            op.enabled = op.id == b.wall;
        }
    });
    const machine::Machine& machine =
        machineFor(b.doc.project(), *b.doc.project().findSetup(b.setupId));
    const auto post = [&](const char* id, const Json& options) {
        return postSetup(b.doc, b.setupId, machine, post::builtinPost(id), b.cancel, b.progress,
                         Json{{"program", options}});
    };
    for (const char* id : {"haas-classic-mill", "fanuc-generic-mill", "centroid-cnc12-mill"}) {
        const PostOutput out = post(id, Json::object());
        CAPTURE(id, out.gcode, out.warnings);
        REQUIRE(out.ok());
        const std::size_t on = std::min(out.gcode.find("G41"), out.gcode.find("G42"));
        REQUIRE(on != std::string::npos);
        const std::size_t off = out.gcode.find("G40", on);
        REQUIRE(off != std::string::npos);
        const std::size_t start = out.gcode.rfind('\n', off) + 1;
        const std::string line = out.gcode.substr(start, out.gcode.find('\n', off) - start);
        CHECK(line.find_first_of("XY") == std::string::npos);
        CHECK(line.find('Z') != std::string::npos);
    }
    // A MASSO has only the line to take it off along.
    const PostOutput masso = post("masso-g3-mill", Json{{"cutterCompensation", true}});
    CAPTURE(masso.gcode, masso.errors);
    CHECK_FALSE(masso.ok());
    REQUIRE_FALSE(masso.errors.empty());
    CHECK(masso.errors.front().find("that would cut the part here") != std::string::npos);
}

TEST_CASE("a lead line across a pocket is shortened, and every mill post takes it",
          "[document][simulate][post][builtin][compensation]") {
    // As set, the line would start and end 1.5 mm from the far wall.
    Block b;
    b.set("compensation", "control");
    b.set("lead_length", kPocketWidth - 3.3 - 1.5);
    // From the middle of the long wall. Automatic would start where the whole line fits, along the
    // pocket (DL-0151).
    ::ocam::test::edit(b.doc).modify("start on the long wall", [&](Project& p) {
        ShapeRef start{b.modelId, cad::SubShapeType::Vertex, 1, {}};
        start.signature.centroid =
            Vec3(kPocketX + 0.5 * kPocketLength, kPocketY, kHeight - kPocketDepth);
        p.findOperation(b.wall)->startPoint = start;
    });
    CHECK_FALSE(b.simulate().comparison->hasGouges());
    const auto program =
        generateToolpath(b.doc, *b.doc.project().findSetup(b.setupId),
                         *b.doc.project().findOperation(b.wall), b.cancel, b.progress);
    CHECK(program.warnings ==
          std::vector<std::string>{
              "lead-in line shortened to 7.6 mm where it would gouge the part",
              "lead-out line shortened to 7.6 mm where it would gouge the part"});
    ::ocam::test::edit(b.doc).modify("the pocket's wall only", [&](Project& p) {
        for (Operation& op : p.findSetup(b.setupId)->operations) {
            op.enabled = op.id == b.wall;
        }
    });
    const machine::Machine& machine =
        machineFor(b.doc.project(), *b.doc.project().findSetup(b.setupId));
    for (const char* id :
         {"haas-classic-mill", "fanuc-generic-mill", "centroid-cnc12-mill", "masso-g3-mill"}) {
        const bool masso = std::string(id) == "masso-g3-mill";
        const Json options = masso ? Json{{"cutterCompensation", true}} : Json::object();
        // Shortened, and the shortest there is; a MASSO refuses a line of the tool's radius.
        for (const double length : {kPocketWidth - 3.3 - 1.5, 3.3, 3.0}) {
            b.set("lead_length", length);
            const PostOutput out = postSetup(b.doc, b.setupId, machine, post::builtinPost(id),
                                             b.cancel, b.progress, Json{{"program", options}});
            CAPTURE(id, length, out.gcode, out.errors);
            CHECK(out.ok() == !(masso && length == 3.0));
        }
    }
}

TEST_CASE("vertical leads with G41/G42 simulate without a gouge", "[document][simulate]"
                                                                  "[compensation]") {
    Block b;
    b.set("lead_length", 6.0);
    const SetupSimulation computer = b.simulate();
    CHECK_FALSE(computer.comparison->hasGouges());
    for (const char* mode : {"wear", "inverse_wear", "control"}) {
        for (const bool smoothing : {true, false}) {
            INFO(mode << (smoothing ? "" : ", no smoothing"));
            b.set("compensation", mode);
            b.set("smoothing", smoothing);
            const SetupSimulation sim = b.simulate();
            CHECK_FALSE(sim.comparison->hasGouges());
            CHECK(sim.finalStock().volume() ==
                  Approx(computer.finalStock().volume()).epsilon(0.001));
        }
    }
}
