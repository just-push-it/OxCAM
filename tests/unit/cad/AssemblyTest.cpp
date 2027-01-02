// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FixtureSpecs.hpp"
#include "StepColours.hpp"

#include <ocam/cad/Assembly.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Revolve.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/geom2d/Region.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::fixtures;

namespace {

std::filesystem::path fixture(const char* name) {
    return std::filesystem::path(OCAM_FIXTURE_DIR) / name;
}

bool near(const geom3d::Aabb3& b, const Vec3& lo, const Vec3& hi) {
    // OCCT's bounds carry a small gap; the file is in inches.
    return (b.min - lo).cwiseAbs().maxCoeff() < 1e-3 && (b.max - hi).cwiseAbs().maxCoeff() < 1e-3;
}

} // namespace

TEST_CASE("one STEP file of a whole machine splits into its bodies", "[cad][import][assembly]") {
    using namespace trunnion_machine;
    CancelToken cancel;
    NullProgress progress;
    const auto parts = cad::importStepAssembly(fixture("trunnion_machine.step"), cancel, progress);
    REQUIRE(parts.size() == static_cast<std::size_t>(kBodies));
    auto only = [&](const std::string& name) -> const cad::AssemblyPart& {
        const auto n = std::count_if(parts.begin(), parts.end(),
                                     [&](const cad::AssemblyPart& p) { return p.name == name; });
        REQUIRE(n == 1);
        return *std::find_if(parts.begin(), parts.end(),
                             [&](const cad::AssemblyPart& p) { return p.name == name; });
    };
    // Each body by its own name from the file, where the file places it (in millimetres; the
    // file is in inches).
    for (const char* name :
         {"base", "enclosure", "column", "saddle", "x table", "support left", "support right",
          "cradle", "rotary table", "spindle nose", "spindle head"}) {
        CAPTURE(name);
        const auto& p = only(name);
        CHECK(p.solids == 1);
        CHECK(p.path == std::vector<std::string>{"Demo trunnion machine"});
    }
    CHECK(near(only("support right").model.info().bounds, Vec3(kSupportInner, -130, -320),
               Vec3(410, 130, 60)));
    CHECK(near(only("enclosure").model.info().bounds, Vec3(-kEnclosureX, -800, -800),
               Vec3(kEnclosureX, kEnclosureBack, 1500)));
    CHECK(near(only("spindle head").model.info().bounds, Vec3(-250, -150, kSpindleZ + 110),
               Vec3(250, kColumnFront, kSpindleZ + 800)));
    CHECK(only("cradle").colour == 0xC28A3Au);
    // Bodies without a name take the product's, numbered.
    const auto bolts = std::count_if(parts.begin(), parts.end(), [](const cad::AssemblyPart& p) {
        return p.name.rfind("Demo trunnion machine ", 0) == 0 && p.colour == 0x30343Au;
    });
    CHECK(bolts == kBolts);
}

TEST_CASE("STEP assemblies split into placed, named parts", "[cad][import][assembly]") {
    using namespace trunnion_machine;
    CancelToken cancel;
    NullProgress progress;
    const auto parts = cad::importStepAssembly(fixture("trunnion_assembly.step"), cancel, progress);
    REQUIRE(parts.size() == static_cast<std::size_t>(kAssemblyParts));
    auto find = [&](const std::string& name) {
        std::vector<const cad::AssemblyPart*> out;
        for (const auto& p : parts) {
            if (p.name == name) {
                out.push_back(&p);
            }
        }
        return out;
    };
    // Placed where the assembly puts them, in millimetres (the file is in inches).
    const auto column = find("column");
    REQUIRE(column.size() == 1);
    CHECK(
        near(column[0]->model.info().bounds, Vec3(-320, kColumnFront, -420), Vec3(320, 900, 1300)));
    CHECK(column[0]->path == std::vector<std::string>{"Demo trunnion machine", "Frame"});
    CHECK(column[0]->solids == 1);
    // One product, two instances.
    const auto supports = find("support");
    REQUIRE(supports.size() == 2);
    std::vector<double> xs{supports[0]->model.info().bounds.min.x(),
                           supports[1]->model.info().bounds.min.x()};
    std::sort(xs.begin(), xs.end());
    CHECK(std::abs(xs[0] + 410) < 1e-3);
    CHECK(std::abs(xs[1] - kSupportInner) < 1e-3);
    // Nested subassemblies.
    const auto bolts = find("bolt");
    REQUIRE(bolts.size() == static_cast<std::size_t>(kBolts));
    CHECK(bolts[0]->path == std::vector<std::string>{"Demo trunnion machine", "Frame", "Bolts"});
    // Colours from the file.
    const auto cradle = find("cradle");
    REQUIRE(cradle.size() == 1);
    REQUIRE(cradle[0]->colour);
    CHECK(*cradle[0]->colour == 0xC28A3Au);
}

TEST_CASE("STEP files without structure split into solids", "[cad][import][assembly]") {
    CancelToken cancel;
    NullProgress progress;
    // vise_jaws.step: two jaws, one shape.
    const auto parts = cad::importStepAssembly(fixture("vise_jaws.step"), cancel, progress);
    REQUIRE(parts.size() == 2);
    CHECK(parts[0].name == "vise_jaws 1");
    CHECK(parts[1].name == "vise_jaws 2");
    CHECK(parts[0].solids == 1);
    // A single solid stays one part.
    const auto block = cad::importStepAssembly(fixture("block_pocket.step"), cancel, progress);
    REQUIRE(block.size() == 1);
    CHECK(block[0].name == "block_pocket");
    CHECK_THROWS_AS(cad::importStepAssembly(fixture("missing.step"), cancel, progress), Error);
    CancelToken cancelled;
    cancelled.requestCancel();
    CHECK_THROWS_AS(cad::importStepAssembly(fixture("trunnion_machine.step"), cancelled, progress),
                    OperationCancelled);
}

TEST_CASE("a part written to STEP after an assembly was read keeps every face",
          "[cad][import][assembly]") {
    CancelToken cancel;
    NullProgress progress;
    REQUIRE(cad::importStepAssembly(fixture("vise_assembly.step"), cancel, progress).size() == 3);
    // Turned, with a taper each way: one of the cones gets smaller along its axis.
    const cad::Model turned =
        cad::revolvedAboutZ({{0, 0}, {0, 10}, {10, 15}, {20, 15}, {30, 10}, {30, 0}});
    // Milled, with a round-cornered pocket, as soft jaws are.
    const double quarter = geom2d::bulgeFromSweep(0.5 * kPi);
    const geom2d::Polyline outline({{{5, 0}, 0},
                                    {{35, 0}, quarter},
                                    {{40, 5}, 0},
                                    {{40, 25}, quarter},
                                    {{35, 30}, 0},
                                    {{5, 30}, quarter},
                                    {{0, 25}, 0},
                                    {{0, 5}, quarter}},
                                   true);
    const cad::Model milled = cad::subtracted(cad::boxSolid(Vec3(-10, -10, -5), Vec3(60, 50, 15)),
                                              cad::regionSolid({outline, {}}, 0.0, 12.0));
    for (const cad::Model& part : {turned, milled}) {
        const cad::ModelInfo was = part.info();
        CAPTURE(was.faces);
        const cad::ModelInfo back =
            cad::Model::importStepData(part.exportStepData(), "part", cancel, progress).info();
        CHECK(back.solids == 1);
        CHECK(back.faces == was.faces);
        CHECK(std::abs(back.volume - was.volume) < 1e-6 * was.volume);
    }
    // The pocket's four corners face their own axis. OxCAM turns a face the right way round when
    // it reads the file, other programs may not, so this looks at the file itself.
    const std::string text = milled.exportStepData();
    static const std::regex face(R"(ADVANCED_FACE\('[^']*',\([^)]*\),\s*(#\d+),\s*\.([TF])\.\))");
    int corners = 0;
    for (std::sregex_iterator it(text.begin(), text.end(), face), end; it != end; ++it) {
        if (text.find("\n" + (*it)[1].str() + " = CYLINDRICAL_SURFACE(") != std::string::npos) {
            CHECK((*it)[2] == "F");
            ++corners;
        }
    }
    CHECK(corners == 4);
}

TEST_CASE("a colour set in the assembly never refuses a STEP file (#555)",
          "[cad][import][assembly]") {
    const test::StepText step = test::colouredInAssembly(fixture("vise_assembly.step"));
    CancelToken cancel;
    NullProgress progress;
    const cad::Model plain = cad::Model::importStep(fixture("vise_assembly.step"));
    const cad::Model part = cad::Model::importStepData(step.text, "vise", cancel, progress);
    CHECK(part.info().solids == plain.info().solids);
    CHECK(std::abs(part.info().volume - plain.info().volume) < 1e-6 * plain.info().volume);
    const test::TemporaryStep file("oxcam_coloured_in_assembly.step", step.text);
    const auto parts = cad::importStepAssembly(file.path(), cancel, progress);
    REQUIRE(parts.size() == 3);
    for (const cad::AssemblyPart& p : parts) {
        CHECK(p.colour == 0x808080u);
    }
}

namespace {

// The parameters of an entry's text, "a,(b,c),'d'" split at the outer commas.
std::vector<std::string> parameters(const std::string& list) {
    std::vector<std::string> out(1);
    int depth = 0;
    bool quoted = false;
    for (const char c : list) {
        if (c == '\'') {
            quoted = !quoted;
        } else if (!quoted && (c == '(' || c == ')')) {
            depth += c == '(' ? 1 : -1;
        } else if (!quoted && depth == 0 && c == ',') {
            out.emplace_back();
            continue;
        }
        out.back() += c;
    }
    return out;
}

} // namespace

TEST_CASE("a style that cannot be read costs a STEP file no more than its colour (#555)",
          "[cad][import][assembly]") {
    const test::StepText vise(fixture("vise_assembly.step"));
    const auto components = test::stepComponents(vise.text);
    REQUIRE(components.size() == 3);
    const auto& [shape, solid, placement] = components[1];
    // The styles of the second part: every kind of entry OpenCASCADE takes colours through. Each
    // is damaged below, one at a time.
    const std::vector<std::pair<std::string, std::string>> styles = {
        {"COLOUR_RGB", "'',1.,0.,0."},                                  // #9001
        {"FILL_AREA_STYLE_COLOUR", "'',#9001"},                         // #9002
        {"FILL_AREA_STYLE", "'',(#9002)"},                              // #9003
        {"SURFACE_STYLE_FILL_AREA", "#9003"},                           // #9004
        {"SURFACE_STYLE_TRANSPARENT", "0.5"},                           // #9005
        {"SURFACE_STYLE_REFLECTANCE_AMBIENT", "0.1"},                   // #9006
        {"SURFACE_STYLE_RENDERING_WITH_PROPERTIES",                     //
         ".NORMAL_SHADING.,#9001,(#9005,#9006)"},                       // #9007
        {"DRAUGHTING_PRE_DEFINED_COLOUR", "'green'"},                   // #9008
        {"DRAUGHTING_PRE_DEFINED_CURVE_FONT", "'continuous'"},          // #9009
        {"CURVE_STYLE", "'',#9009,POSITIVE_LENGTH_MEASURE(0.1),#9008"}, // #9010
        {"SURFACE_STYLE_BOUNDARY", "#9010"},                            // #9011
        {"SURFACE_SIDE_STYLE", "'',(#9004,#9011,#9007)"},               // #9012
        {"SURFACE_STYLE_USAGE", ".BOTH.,#9012"},                        // #9013
        {"PRESENTATION_STYLE_ASSIGNMENT", "(#9013,#9010)"},             // #9014
        {"STYLED_ITEM", "'',(#9014)," + solid},                         // #9015
        {"OVER_RIDING_STYLED_ITEM", "'',(#9014)," + solid + ",#9015"},  // #9016
        {"PRESENTATION_STYLE_BY_CONTEXT", "(#9013)," + shape},          // #9017
        {"CONTEXT_DEPENDENT_OVER_RIDING_STYLED_ITEM",                   //
         "'',(#9014)," + shape + ",#9016,(" + placement + ")"},         // #9018
        {"STYLED_ITEM", "'',(#9017)," + solid},                         // #9019
        {"INVISIBILITY", "(#9019)"},                                    // #9020
        {"PRESENTATION_LAYER_ASSIGNMENT", "'1','',(#9015)"},            // #9021
        {"DRAUGHTING_MODEL", "'',(#9015),#9100"},                       // #9022
        {"MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION",     //
         "'',(#9015,#9016,#9018,#9019,#9108),#9100"},                   // #9023
    };
    // The third part's own colour, which must stay.
    const std::string blue = "#9100=REPRESENTATION_CONTEXT('','3D');\n"
                             "#9101=COLOUR_RGB('',0.,0.,1.);\n"
                             "#9102=FILL_AREA_STYLE_COLOUR('',#9101);\n"
                             "#9103=FILL_AREA_STYLE('',(#9102));\n"
                             "#9104=SURFACE_STYLE_FILL_AREA(#9103);\n"
                             "#9105=SURFACE_SIDE_STYLE('',(#9104));\n"
                             "#9106=SURFACE_STYLE_USAGE(.BOTH.,#9105);\n"
                             "#9107=PRESENTATION_STYLE_ASSIGNMENT((#9106));\n"
                             "#9108=STYLED_ITEM('',(#9107)," +
                             components[2].solid +
                             ");\n"
                             "#9109=SURFACE_STYLE_REFLECTANCE_AMBIENT_DIFFUSE_SPECULAR("
                             "0.1,0.5,0.4,10.,#9101);\n";
    CancelToken cancel;
    NullProgress progress;
    // Imports the file with style `at` holding `list` instead; the second part's colour.
    const auto imported = [&](std::size_t at, const std::string& list) {
        test::StepText step = vise;
        std::string entries = blue;
        for (std::size_t i = 0; i < styles.size(); ++i) {
            entries += "#" + std::to_string(9001 + i) + "=" + styles[i].first + "(" +
                       (i == at ? list : styles[i].second) + ");\n";
        }
        step.add(entries);
        INFO("#" << 9001 + at << " " << styles[at].first << "(" << list << ")");
        std::optional<std::uint32_t> colour;
        CHECK_NOTHROW(cad::Model::importStepData(step.text, "vise", cancel, progress));
        const test::TemporaryStep file("oxcam_damaged_style.step", step.text);
        std::vector<cad::AssemblyPart> parts;
        CHECK_NOTHROW(parts = cad::importStepAssembly(file.path(), cancel, progress));
        CHECK(parts.size() == 3);
        if (parts.size() == 3) {
            CHECK(parts[2].colour == 0x0000FFu);
            colour = parts[1].colour;
        }
        return colour;
    };
    CHECK(imported(0, styles[0].second) == 0xFF0000u);
    for (std::size_t at = 0; at < styles.size(); ++at) {
        const auto params = parameters(styles[at].second);
        imported(at, ""); // no parameters at all
        for (std::size_t p = 0; p < params.size(); ++p) {
            // Left out, a reference to nothing, one to an entity of another kind (a placement),
            // an empty list, a list of those.
            for (const std::string& bad : {std::string("$"), std::string("#9999"), placement,
                                           std::string("()"), "(#9999,$," + placement + ")"}) {
                if (styles[at].first == "PRESENTATION_STYLE_BY_CONTEXT" && p == 0 &&
                    bad.find('$') != std::string::npos && bad.size() > 1) {
                    continue; // crashes OpenCASCADE while it parses the file (as #514)
                }
                std::string list;
                for (std::size_t k = 0; k < params.size(); ++k) {
                    list += (k == 0 ? "" : ",") + (k == p ? bad : params[k]);
                }
                imported(at, list);
            }
        }
    }
    // A rendering property OpenCASCADE does not know (#9109) beside one it does.
    CHECK(imported(6, ".NORMAL_SHADING.,#9001,(#9005,#9109)") == 0xFF0000u);
    // Read without a complaint, but nothing OpenCASCADE can follow: a component below zero, a
    // style that overrides itself, two that override each other.
    imported(0, "'',-1.,0.,0.");
    imported(15, "'',(#9014)," + solid + ",#9016");
    imported(15, "'',(#9014)," + solid + ",#9018");
    // Loops of other references, all the way up from the part: a style whose context is the
    // representation that holds it (valid), one holding the item it is the style of.
    CHECK(imported(16, "(#9013),#9023") == 0xFF0000u);
    imported(13, "(#9013,#9018)");
    imported(21, "'',(#9015,#9018,#9022),#9100");
    imported(17, "'',(#9014,#9017)," + shape + ",#9016,(#9023)");
}
