// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A setup keeping the workholding of the setup its stock comes from (DL-0101): the jaws where
// they closed there, one clamped unit with the stock and the part, moved on the machine by the
// setup's own placement.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/machine/Model.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);

bool near(const Vec3& a, const Vec3& b, double tolerance = 1e-6) {
    return (a - b).norm() < tolerance;
}

/// The bodies of a setup's fixtures and workholding, project frame, by name.
std::vector<std::pair<std::string, geom3d::Aabb3>> bodiesInProject(const Document& doc,
                                                                   const Setup& setup) {
    std::vector<std::pair<std::string, geom3d::Aabb3>> out;
    for (sim::FixtureBody body : fixtureBodiesInWcs(doc, setup)) {
        body.mesh.transform(setup.wcs.toParent());
        out.emplace_back(body.name, body.mesh.bounds());
    }
    std::sort(out.begin(), out.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

bool sameBodies(const std::vector<std::pair<std::string, geom3d::Aabb3>>& a,
                const std::vector<std::pair<std::string, geom3d::Aabb3>>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t k = 0; k < a.size(); ++k) {
        if (a[k].first != b[k].first || !near(a[k].second.min, b[k].second.min, 1e-6) ||
            !near(a[k].second.max, b[k].second.max, 1e-6)) {
            return false;
        }
    }
    return true;
}

/// block_pocket profiled in a vise ("First side"), and a second setup on the same part whose
/// stock is what the first left, its WCS turned 90 degrees about Z and moved.
struct ViseSetups {
    Document doc;
    Uuid first;
    Uuid second;
    CancelToken cancel;
    NullProgress progress;

    explicit ViseSetups(int rotation) {
        const WorkholdingPackage vise = loadWorkholdingFile(kFixtures / "vise.ocamhold");
        const Uuid model =
            ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
        first = ::ocam::test::edit(doc).addSetup(model);
        const tooling::Tool mill =
            testing::withPreset(tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0));
        const cad::Model& block = *doc.model(model);
        ShapeRef bottom;
        for (const auto& f : cad::findPlanarFaces(block)) {
            if (std::abs(f.height) < 1e-6) {
                bottom = {model, cad::SubShapeType::Face, f.face,
                          cad::signatureOf(block, cad::SubShapeType::Face, f.face)};
            }
        }
        Operation profile;
        profile.name = "Profile";
        profile.type = "contour2d";
        profile.toolId = mill.id;
        profile.presetId = mill.presets.front().id;
        profile.geometry = {bottom};
        profile.presetOverrides = testing::stepDown(6.0);
        // The second setup's profile is one level 31 deep, past the 22 mm of flute: with Shank /
        // neck, Avoid / trim would leave nothing of it and refuse it (#403). The vise is what
        // these tests are about.
        profile.parameters = Json{{"check_shank", false}};
        ::ocam::test::edit(doc).modify("First side", [&](Project& p) {
            p.tools.tools.push_back(mill);
            Setup& s = *p.findSetup(first);
            s.name = "First side";
            s.operations.push_back(profile);
        });
        doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), first);
        ::ocam::test::edit(doc).modify("Vise", [&](Project& p) {
            SetupWorkholding& w = *p.findSetup(first)->workholding;
            w.rotation = rotation;
            w.gripDepth = fixtures::vise::kGripDepth;
        });
        second = ::ocam::test::edit(doc).addSetup(model);
        ::ocam::test::edit(doc).modify("Second setup", [&](Project& p) {
            Setup& s = *p.findSetup(second);
            s.name = "Second setup";
            s.stock = Stock{};
            s.stock.kind = StockKind::FromSetup;
            s.stock.sourceSetup = first;
            s.wcs.origin += Vec3(5.0, 3.0, 0.0);
            s.wcs.xAxis = Vec3::UnitY();
            // The stock turned with it (DL-0103): a workholding of this setup's own stands
            // along these.
            s.stockAxes = StockAxes{Vec3::UnitY(), Vec3::UnitZ(), std::nullopt};
            Operation again = profile;
            again.id = Uuid::generate();
            s.operations = {again};
        });
    }

    const Setup& setup(const Uuid& id) const { return *doc.project().findSetup(id); }

    /// The second setup's stock option, through the command layer (ADR-0010).
    void link(bool on) {
        commands::run(
            doc, "setup.stock",
            Json{{"setup", second.toString()}, {"stock", Json{{"workholding_from_source", on}}}});
    }
};

/// The generic 4th-axis mill with a faceplate on A: its face 180 mm left of machine zero.
machine::Machine fourthAxisWithFaceplate() {
    machine::Machine m = machine::genericMill4A();
    m.id = "fourth-axis-faceplate";
    m.name = "4th axis with a faceplate";
    m.model = machine::defaultModel(m);
    machine::Component c;
    c.shape = machine::Component::Shape::Cylinder;
    c.base = Vec3(-200, 0, 0);
    c.axis = Vec3::UnitX();
    c.radius = 80.0;
    c.length = 20.0;
    machine::ModelPart faceplate = machine::makePart("faceplate", machine::componentMesh(c));
    faceplate.carrier = "A";
    m.model.parts.push_back(faceplate);
    return m;
}

} // namespace

TEST_CASE("a setup keeps its source's vise where its jaws closed",
          "[document][workholding][keep-workholding]") {
    ViseSetups f(90);
    const Setup* second = &f.setup(f.second);
    REQUIRE_FALSE(second->workholding);
    // Generated with nothing holding it: the profile runs through where the jaws will be.
    const toolpath::Toolpath free =
        generateToolpath(f.doc, *second, second->operations.front(), f.cancel, f.progress);

    f.link(true);
    const Setup& first = f.setup(f.first);
    second = &f.setup(f.second);
    CHECK(second->stock.workholdingFromSource);
    REQUIRE(second->workholding);
    CHECK(*second->workholding == *first.workholding);
    CHECK(second->fixtures == first.fixtures);
    CHECK(second->machine == first.machine);
    CHECK(second->placement == first.placement);
    CHECK(f.doc.project().validate().empty());

    // The vise and its jaws are where they closed in the first setup, not posed again in this
    // setup's WCS (turned 90 degrees): the same bodies at the same places in the project.
    const auto pose1 = setupWorkholdingPose(f.doc, first);
    const auto pose2 = setupWorkholdingPose(f.doc, *second);
    REQUIRE(pose1);
    REQUIRE(pose2);
    CHECK(pose2->travel == pose1->travel);
    CHECK_THAT(pose2->opening, WithinAbs(pose1->opening, 1e-9));
    CHECK(near(second->wcs.toParent() * pose2->mount, first.wcs.toParent() * pose1->mount));
    CHECK(bodiesInProject(f.doc, first).size() == 3);
    CHECK(sameBodies(bodiesInProject(f.doc, *second), bodiesInProject(f.doc, first)));

    // A change to the first setup's vise follows.
    ::ocam::test::edit(f.doc).modify("Deeper", [&](Project& p) {
        p.findSetup(f.first)->workholding->gripDepth = fixtures::vise::kGripDepth + 2.0;
    });
    second = &f.setup(f.second);
    CHECK(second->workholding->gripDepth == fixtures::vise::kGripDepth + 2.0);
    CHECK(sameBodies(bodiesInProject(f.doc, *second), bodiesInProject(f.doc, f.setup(f.first))));
    ::ocam::test::edit(f.doc).modify("Back", [&](Project& p) {
        p.findSetup(f.first)->workholding->gripDepth = fixtures::vise::kGripDepth;
    });
    second = &f.setup(f.second);

    // It is set up in the first setup, not here.
    CHECK_THROWS_WITH(
        commands::run(f.doc, "setup.workholding",
                      Json{{"setup", f.second.toString()}, {"fields", Json{{"rotation", 0}}}}),
        ContainsSubstring("keeps the workholding of setup 'First side'"));
    second = &f.setup(f.second); // the refused command put the project back

    // Toolpaths keep clear of it, and the simulation checks against it: the toolpath generated
    // now is clear, the one generated without it runs into the jaws.
    const toolpath::Toolpath held =
        generateToolpath(f.doc, *second, second->operations.front(), f.cancel, f.progress);
    CHECK(std::none_of(held.warnings.begin(), held.warnings.end(), [](const std::string& w) {
        return w.find("trimmed") != std::string::npos; // no warning under Avoid / trim (#176)
    }));
    SimulationOptions options;
    options.compare = false;
    options.resolution = 1.0;
    const SetupSimulation clear = simulateSetup(f.doc, f.second, options, f.cancel, f.progress);
    CHECK_FALSE(clear.hasErrors());
    CHECK(clear.fixtureCollisionCount() == 0);
    options.toolpathFor = [&](const Operation& op) {
        return op.id == second->operations.front().id ? std::optional(free) : std::nullopt;
    };
    const SetupSimulation crash = simulateSetup(f.doc, f.second, options, f.cancel, f.progress);
    CHECK(crash.fixtureCollisionCount() > 0);

    // Saved and opened again: the link is kept; files without it read as before.
    const auto path = std::filesystem::temp_directory_path() / "oxcam_test_vise_link.ocam";
    f.doc.save(path);
    const Document opened = Document::open(path);
    std::filesystem::remove(path);
    CHECK(opened.project() == f.doc.project());
    CHECK(opened.project().findSetup(f.second)->stock.workholdingFromSource);
    Json stock = toJson(f.doc.project()).at("setups").at(1).at("stock");
    CHECK(stock.at("workholding_from_source") == true);
    stock.erase("workholding_from_source");
    Json file = toJson(f.doc.project());
    file["setups"][1]["stock"] = stock;
    CHECK_FALSE(projectFromJson(file).findSetup(f.second)->stock.workholdingFromSource);

    // Turned off, the setup keeps a copy of its own: posed along its own stock axes (turned), it no
    // longer follows the first setup.
    f.link(false);
    second = &f.setup(f.second);
    CHECK_FALSE(second->stock.workholdingFromSource);
    REQUIRE(second->workholding);
    CHECK(*second->workholding == *f.setup(f.first).workholding);
    CHECK_FALSE(
        sameBodies(bodiesInProject(f.doc, *second), bodiesInProject(f.doc, f.setup(f.first))));
    ::ocam::test::edit(f.doc).modify(
        "Turn", [&](Project& p) { p.findSetup(f.first)->workholding->rotation = 0; });
    CHECK(f.setup(f.second).workholding->rotation == 90);
}

TEST_CASE("a lathe setup keeps its source's chuck where its jaws closed",
          "[document][workholding][keep-workholding][chuck]") {
    using namespace fixtures::chuck;
    Document doc = Document::open(kFixtures / "chuck_project.ocam");
    CancelToken cancel;
    NullProgress progress;
    const Uuid firstId = doc.project().setups.front().id;
    Uuid secondId;
    // A second setup going on with what the first left, its finishing pass again, still in the
    // first setup's chuck.
    ::ocam::test::edit(doc).modify("Second setup", [&](Project& p) {
        Setup two = *p.findSetup(firstId);
        two.id = Uuid::generate();
        two.name = "Same clamping";
        two.workholding.reset();
        two.stock = Stock{};
        two.stock.kind = StockKind::FromSetup;
        two.stock.sourceSetup = firstId;
        two.stock.workholdingFromSource = true;
        two.operations.clear();
        for (const Operation& op : p.findSetup(firstId)->operations) {
            if (op.type == "turn_finish") {
                Operation again = op;
                again.id = Uuid::generate();
                two.operations.push_back(again);
            }
        }
        p.setups.push_back(two);
        secondId = two.id;
    });
    const auto first = [&]() -> const Setup& {
        return *doc.project().findSetup(firstId);
    };
    const auto second = [&]() -> const Setup& {
        return *doc.project().findSetup(secondId);
    };
    REQUIRE(second().workholding);
    CHECK(*second().workholding == *first().workholding);
    REQUIRE(second().operations.size() == 1);
    CHECK(doc.project().validate().empty());

    // The chuck as it closed in the first setup: the same travel and the same parts.
    const auto pose1 = setupWorkholdingPose(doc, first());
    const auto pose2 = setupWorkholdingPose(doc, second());
    REQUIRE(pose1);
    REQUIRE(pose2);
    CHECK(pose2->travel == pose1->travel);
    REQUIRE(pose2->parts.size() == pose1->parts.size());
    for (std::size_t k = 0; k < pose1->parts.size(); ++k) {
        CHECK(pose2->parts[k].toWcs.isApprox(pose1->parts[k].toWcs, 1e-9));
    }
    CHECK(latheBodies(doc, second(), 0.0).size() == latheBodies(doc, first(), 0.0).size());
    const toolpath::Toolpath tp =
        generateToolpath(doc, second(), second().operations.front(), cancel, progress);
    CHECK_FALSE(tp.moves.empty());
    CHECK(std::none_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
        return w.find("closes on the first stock") != std::string::npos;
    }));

    // Gripped deeper in the first setup: the second setup's finishing stops in front of the jaws
    // too.
    ::ocam::test::edit(doc).modify(
        "Grip it deeper", [&](Project& p) { p.findSetup(firstId)->workholding->gripDepth = 27.0; });
    CHECK(second().workholding->gripDepth == 27.0);
    const toolpath::Toolpath deep =
        generateToolpath(doc, second(), second().operations.front(), cancel, progress);
    for (const toolpath::Move& m : deep.moves) {
        CHECK(m.end.z() > -78.0 + second().fixtureClearance - 1e-6);
    }
    SimulationOptions options;
    options.compare = false;
    const SetupSimulation sim = simulateSetup(doc, secondId, options, cancel, progress);
    CHECK_FALSE(sim.hasErrors());
    CHECK(sim.fixtureCollisionCount() == 0);
}

TEST_CASE("the same clamped vise moved onto a 4th axis",
          "[document][workholding][keep-workholding]") {
    // Jaws on the block's ends (along X), so its front stays free to cut.
    ViseSetups f(0);
    f.link(true);
    const machine::Machine m = fourthAxisWithFaceplate();
    const Vec3 faceplate(-180, 0, 0);
    // The vise's mount (its base's bottom) on the faceplate, its up (project +Z) along +X, out of
    // the faceplate: turned 90 degrees about Y. Facing the block's front, now turned up by A.
    const Uuid millId = f.doc.project().tools.tools.front().id;
    const Uuid presetId = f.doc.project().tools.tools.front().presets.front().id;
    ::ocam::test::edit(f.doc).modify("On the 4th axis", [&](Project& p) {
        p.machines.push_back(m);
        Setup& s = *p.findSetup(f.second);
        s.machine = m.id;
        SetupPlacement placement;
        placement.carrier = "A";
        placement.target = faceplate;
        placement.mountPoint = MountPoint::WorkholdingDatum;
        placement.rotation = Vec3(0, 90, 0);
        s.placement = placement;
        s.wcs = p.findSetup(f.first)->wcs;
        Operation front;
        front.name = "Front";
        front.type = "facing";
        front.toolId = millId;
        front.presetId = presetId;
        front.orientation = ToolOrientation{Vec3::UnitX(), -Vec3::UnitY(), 0};
        s.operations = {front};
    });
    const Setup& first = f.setup(f.first);
    const Setup& second = f.setup(f.second);
    CHECK(f.doc.project().validate().empty());
    // Inside the vise nothing moved.
    CHECK(*second.workholding == *first.workholding);
    CHECK(sameBodies(bodiesInProject(f.doc, second), bodiesInProject(f.doc, first)));

    // On the machine the whole unit moved: the vise's mount on the faceplate, its up along +X,
    // every body of it beyond the faceplate; the first setup stays on the table.
    const auto pose = setupWorkholdingPose(f.doc, second);
    REQUIRE(pose);
    const machine::WorkMount mount = workMount(withPlacedWorkholding(f.doc, second), m);
    CHECK(mount.carrier == "A");
    CHECK(near(mount.wcs * pose->mount, faceplate, 1e-6));
    const Transform3 projectOnIt = mount.wcs * second.wcs.toParent().inverse();
    CHECK(near(projectOnIt.linear() * Vec3::UnitZ(), Vec3::UnitX(), 1e-9));
    double lowest = 1e9;
    for (sim::FixtureBody body : fixtureBodiesInWcs(f.doc, second)) {
        body.mesh.transform(mount.wcs);
        lowest = std::min(lowest, body.mesh.bounds().min.x());
    }
    CHECK_THAT(lowest, WithinAbs(faceplate.x(), 1e-3));
    const machine::Machine& table = machineFor(f.doc.project(), first);
    CHECK(workMount(withPlacedWorkholding(f.doc, first), table).carrier != "A");

    // The simulation puts the work, vise and all, where the placement says, carried by A.
    SimulationOptions options;
    options.compare = false;
    options.resolution = 1.0;
    const SetupSimulation sim = simulateSetup(f.doc, f.second, options, f.cancel, f.progress);
    REQUIRE(sim.operations.size() == 1);
    const OperationSimulation& op = sim.operations.front();
    INFO(op.error);
    CHECK(op.error.empty());
    REQUIRE(op.mount);
    CHECK(op.mount->carrier == "A");
    CHECK(sim.fixtureCollisionCount() == 0);

    // A duplicate keeps the link and stays on the 4th axis.
    const Json copy = commands::run(f.doc, "setup.duplicate", Json{{"setup", f.second.toString()}});
    const Setup& twin = *f.doc.project().findSetup(*Uuid::parse(copy.at("id").get<std::string>()));
    CHECK(linksWorkholding(twin));
    CHECK(twin.machine == m.id);
    CHECK(twin.placement == f.setup(f.second).placement);
}
