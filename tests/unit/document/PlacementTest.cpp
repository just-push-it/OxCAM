// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Setup placements (DL-0037): the work snapped onto a machine's geometry, carried by the axis
// under it, and solve, the post and the simulation using where it sits.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/ToolpathCache.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/machine/Model.hpp>
#include <ocam/post/Post.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

bool near(const Vec3& a, const Vec3& b, double tolerance = 1e-6) {
    return (a - b).norm() < tolerance;
}

geom3d::Mesh solid(machine::Component::Shape shape, const Vec3& a, const Vec3& b, double radius = 0,
                   double length = 0) {
    machine::Component c;
    c.shape = shape;
    c.min = a;
    c.max = b;
    c.base = a;
    c.axis = b;
    c.radius = radius;
    c.length = length;
    return machine::componentMesh(c);
}

/// The generic A/C trunnion with a zero-point plate 50 mm tall on its round table (on C).
machine::Machine trunnionWithPlate() {
    machine::Machine m = machine::genericMill5TableAC();
    m.id = "trunnion-plate";
    m.name = "Trunnion with a zero-point plate";
    m.model = machine::defaultModel(m);
    machine::ModelPart plate =
        machine::makePart("zero-point plate", solid(machine::Component::Shape::Box,
                                                    Vec3(-60, -60, 0), Vec3(60, 60, 50)));
    plate.carrier = "C";
    m.model.parts.push_back(plate);
    return m;
}

/// The generic 4th-axis mill with a faceplate on A: its face 180 mm left of machine zero.
machine::Machine fourthAxisWithFaceplate() {
    machine::Machine m = machine::genericMill4A();
    m.id = "fourth-axis-faceplate";
    m.name = "4th axis with a faceplate";
    m.model = machine::defaultModel(m);
    machine::ModelPart faceplate =
        machine::makePart("faceplate", solid(machine::Component::Shape::Cylinder, Vec3(-200, 0, 0),
                                             Vec3::UnitX(), 80.0, 20.0));
    faceplate.carrier = "A";
    m.model.parts.push_back(faceplate);
    machine::ModelPart table =
        machine::makePart("x table", solid(machine::Component::Shape::Box, Vec3(-400, -150, -150),
                                           Vec3(300, 150, -120)));
    table.carrier = "X";
    m.model.parts.push_back(table);
    return m;
}

const machine::ModelPart& partNamed(const machine::Machine& m, const std::string& name) {
    const auto it = std::find_if(m.model.parts.begin(), m.model.parts.end(),
                                 [&](const machine::ModelPart& p) { return p.name == name; });
    REQUIRE(it != m.model.parts.end());
    return *it;
}

/// block_pocket in its default setup (WCS at the stock's top corner (-1, -1, 31), the stock
/// 102 x 62 x 31 mm from z = 0), facing its top and, at an orientation of its own, its front.
struct Block {
    Document doc;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;

    explicit Block(const machine::Machine& machine) {
        const tooling::Tool tool =
            testing::withPreset(tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
        const Uuid modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        ::ocam::test::edit(doc).modify("setup", [&](Project& p) {
            p.tools.tools.push_back(tool);
            p.machines.push_back(machine);
            Setup& s = *p.findSetup(setupId);
            s.machine = machine.id;
            for (const bool front : {false, true}) {
                Operation op;
                op.name = front ? "front" : "top";
                op.type = "facing";
                op.toolId = tool.id;
                op.presetId = tool.presets.front().id;
                if (front) {
                    op.orientation = ToolOrientation{Vec3::UnitX(), -Vec3::UnitY(), 0};
                }
                s.operations.push_back(op);
            }
        });
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }
    const machine::Machine& machine() const { return machineFor(doc.project(), setup()); }

    void place(const SetupPlacement& placement) {
        ::ocam::test::edit(doc).modify(
            "place", [&](Project& p) { p.findSetup(setupId)->placement = placement; });
    }

    /// The lowest Z the front facing is posted at (relative to the setup's work offset).
    double frontLowest() {
        const PostOutput out =
            postSetup(doc, setupId, machine(), defaultPostFor(machine()), cancel, progress);
        INFO((out.errors.empty() ? std::string() : out.errors.front()));
        REQUIRE(out.ok());
        REQUIRE(out.toolpaths.size() == 2);
        double lowest = 1e9;
        for (const auto& mv : out.toolpaths[1].moves) {
            lowest = std::min(lowest, mv.end.z());
        }
        return lowest;
    }

    SetupSimulation simulate() {
        SimulationOptions options;
        options.resolution = 1.0;
        options.compare = false;
        return simulateSetup(doc, setupId, options, cancel, progress);
    }
};

/// The machine puts the tool tip on the work where the simulation shows it, at a move end.
void checkTipOnWork(const SetupSimulation& sim, const OperationSimulation& op) {
    REQUIRE(op.mount);
    REQUIRE_FALSE(op.toolpath.moves.empty());
    const machine::MachineModel model = machine::effectiveModel(*sim.machine);
    const std::size_t k = op.toolpath.moves.size() / 2;
    const Vec3 tip = op.toolpath.moves[k].end;
    const double gauge = sim::gaugeLength(*op.tool);
    const auto position = machine::positionFor(model, op.rotary.angles[k], op.mount->carrier,
                                               op.mount->wcs * tip, gauge);
    REQUIRE(position);
    const machine::ModelPose pose = machine::poseAt(model, *position);
    const Vec3 toolTip = pose.spindle.translation() - gauge * pose.spindle.linear().col(2);
    CHECK(near(toolTip, pose.carried(model, op.mount->carrier) * op.mount->wcs * tip, 1e-6));
}

} // namespace

TEST_CASE("a setup placed on a zero-point plate on the trunnion's table", "[document][placement]") {
    const machine::Machine m = trunnionWithPlate();
    REQUIRE(machine::validateModel(m).empty());
    Block b(m);
    // Not placed: the project origin at the table centre (where A and C meet), as before.
    CHECK(near(wcsInTable(b.setup(), b.machine()).translation(), Vec3(-1, -1, 31)));
    CHECK_THAT(b.frontLowest(), WithinAbs(-31.0, 1e-6));

    // The plate's top, snapped at its centre: carried by C. The stock's bottom centre goes there.
    const machine::MachineModel model = machine::effectiveModel(b.machine());
    const machine::ModelPart plate = partNamed(b.machine(), "zero-point plate");
    SetupPlacement p;
    p.target = machine::snapOnPart(model, plate, Vec3(17, -23, 50), machine::Snap::FaceCentre);
    CHECK(near(p.target, Vec3(0, 0, 50)));
    p.carrier = plate.carrier;
    p.workPoint = Vec3(50, 30, 0);
    b.place(p);
    CHECK(placementProblem(b.setup(), b.machine()).empty());
    // The WCS origin 81 mm above the table centre, 51 mm left, 31 mm in front.
    const machine::WorkMount mount = workMount(b.setup(), b.machine());
    CHECK(mount.carrier == "C");
    CHECK(near(mount.wcs.translation(), Vec3(-51, -31, 81)));
    CHECK(near(wcsInTable(b.setup(), b.machine()).translation(), Vec3(-51, -31, 81)));

    // The front, tilted up by A -90: its face (30 mm in front of the table centre) ends up 30 mm
    // above the centre, 51 mm below the setup's work offset measured at the WCS origin.
    CHECK_THAT(b.frontLowest(), WithinAbs(30.0 - 81.0, 1e-6));

    // The simulation carries the work on C, where the placement puts it.
    const SetupSimulation sim = b.simulate();
    REQUIRE(sim.operations.size() == 2);
    for (const auto& op : sim.operations) {
        INFO(op.name << ": " << op.error);
        CHECK(op.error.empty());
        REQUIRE(op.mount);
        CHECK(op.mount->carrier == "C");
        CHECK(near(op.mount->wcs.translation(), Vec3(-51, -31, 81)));
        checkTipOnWork(sim, op);
    }
    CHECK_THAT(radToDeg(sim.operations[1].rotary.angles.front().a), WithinAbs(-90.0, 1e-6));

    // Turned 90 degrees on the plate (about machine Z, about the plate's centre).
    p.rotation = Vec3(0, 0, 90);
    b.place(p);
    const machine::WorkMount turned = workMount(b.setup(), b.machine());
    CHECK(near(turned.wcs.translation(), Vec3(31, -51, 81)));
    CHECK(near(turned.wcs * Vec3(1, 0, 0) - turned.wcs.translation(), Vec3(0, 1, 0)));
}

TEST_CASE("a setup placed on the A axis faceplate of a 4th axis", "[document][placement]") {
    const machine::Machine m = fourthAxisWithFaceplate();
    REQUIRE(machine::validateModel(m).empty());
    Block b(m);
    CHECK_THAT(b.frontLowest(), WithinAbs(-31.0, 1e-6));

    // The faceplate's face, where the A axis meets it: carried by A.
    const machine::MachineModel model = machine::effectiveModel(b.machine());
    const machine::ModelPart faceplate = partNamed(b.machine(), "faceplate");
    SetupPlacement p;
    p.target =
        machine::snapOnPart(model, faceplate, Vec3(-180, 30, -40), machine::Snap::AxisOnFace);
    CHECK(near(p.target, Vec3(-180, 0, 0), 1e-6));
    p.carrier = faceplate.carrier;
    // The stock's left end, centred on the axis, against the faceplate.
    p.workPoint = Vec3(-1, 30, 15.5);
    b.place(p);
    CHECK(placementProblem(b.setup(), b.machine()).empty());
    const machine::WorkMount mount = workMount(b.setup(), b.machine());
    CHECK(mount.carrier == "A");
    CHECK(near(mount.wcs.translation(), Vec3(-180, -31, 15.5)));
    // From the table centre on the A axis (its point nearest the WCS origin): 31 mm in front of
    // the axis, 15.5 mm above it.
    CHECK(near(wcsInTable(b.setup(), b.machine()).translation(), Vec3(0, -31, 15.5)));

    // A -90 turns the front up: 30 mm in front of the axis becomes 30 mm above it, 14.5 mm above
    // the WCS origin at A 0.
    CHECK_THAT(b.frontLowest(), WithinAbs(30.0 - 15.5, 1e-6));

    const SetupSimulation sim = b.simulate();
    REQUIRE(sim.operations.size() == 2);
    for (const auto& op : sim.operations) {
        INFO(op.name << ": " << op.error);
        CHECK(op.error.empty());
        REQUIRE(op.mount);
        CHECK(op.mount->carrier == "A");
        checkTipOnWork(sim, op);
    }

    // A face of a part no rotary axis carries has no axis to snap to.
    CHECK_THROWS_WITH(machine::snapOnPart(model, partNamed(b.machine(), "x table"),
                                          Vec3(0, 0, -120), machine::Snap::AxisOnFace),
                      ContainsSubstring("no rotary axis carries 'x table'"));
    // The face's centre and the point clicked.
    CHECK(
        near(machine::snapOnPart(model, faceplate, Vec3(-180, 30, -40), machine::Snap::FaceCentre),
             Vec3(-180, 0, 0), 0.5));
    CHECK(near(machine::snapOnPart(model, faceplate, Vec3(-180, 30, -40), machine::Snap::Point),
               Vec3(-180, 30, -40)));
}

TEST_CASE("placements the machine cannot carry are refused, naming why", "[document][placement]") {
    Block b(fourthAxisWithFaceplate());
    SetupPlacement p;
    p.target = Vec3(0, 0, -120);

    SECTION("on the spindle's side") {
        p.carrier = "Z";
        b.place(p);
        CHECK_THAT(placementProblem(b.setup(), b.machine()),
                   ContainsSubstring("the Z axis carries the spindle"));
        const PostOutput out = postSetup(b.doc, b.setupId, b.machine(), defaultPostFor(b.machine()),
                                         b.cancel, b.progress);
        REQUIRE_FALSE(out.ok());
        CHECK_THAT(out.errors.front(), ContainsSubstring("placement on the machine"));
        const SetupSimulation sim = b.simulate();
        CHECK(std::any_of(sim.warnings.begin(), sim.warnings.end(), [](const std::string& w) {
            return w.find("the machine is not simulated") != std::string::npos;
        }));
        for (const auto& op : sim.operations) {
            CHECK_FALSE(op.mount);
        }
    }
    SECTION("on the base while X and Y move the table") {
        p.carrier.clear();
        b.place(p);
        CHECK_THAT(placementProblem(b.setup(), b.machine()),
                   ContainsSubstring("moves the table, but not the machine base"));
    }
    SECTION("on the X table beside the 4th axis: A must stay at 0") {
        p.carrier = "X";
        b.place(p);
        CHECK(placementProblem(b.setup(), b.machine()).empty());
        const PostOutput out = postSetup(b.doc, b.setupId, b.machine(), defaultPostFor(b.machine()),
                                         b.cancel, b.progress);
        REQUIRE_FALSE(out.ok());
        CHECK_THAT(out.errors.front(), ContainsSubstring("front") &&
                                           ContainsSubstring("turns the A axis") &&
                                           ContainsSubstring("does not sit on it"));
        // Without the front, the top facing posts with A at 0.
        ::ocam::test::edit(b.doc).modify("top only", [&](Project& pr) {
            pr.findSetup(b.setupId)->operations[1].enabled = false;
        });
        const PostOutput top = postSetup(b.doc, b.setupId, b.machine(), defaultPostFor(b.machine()),
                                         b.cancel, b.progress);
        INFO((top.errors.empty() ? std::string() : top.errors.front()));
        CHECK(top.ok());
        const SetupSimulation sim = b.simulate();
        REQUIRE(sim.operations.size() == 1);
        REQUIRE(sim.operations[0].mount);
        CHECK(sim.operations[0].mount->carrier == "X");
    }
}

TEST_CASE("workholding snapped onto the machine", "[document][placement]") {
    // The vise of vise_project.ocam stood on the zero-point plate: its base's bottom centre (a
    // point of the work, picked on the workholding) on the plate's top centre.
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "vise_project.ocam");
    const machine::Machine m = trunnionWithPlate();
    const Uuid setupId = doc.project().setups.front().id;
    ::ocam::test::edit(doc).modify("machine", [&](Project& p) {
        p.machines.push_back(m);
        p.findSetup(setupId)->machine = m.id;
    });
    const Setup& setup = *doc.project().findSetup(setupId);
    const std::vector<sim::FixtureBody> bodies = fixtureBodiesInWcs(doc, setup);
    REQUIRE_FALSE(bodies.empty());
    const auto base =
        std::min_element(bodies.begin(), bodies.end(), [](const auto& x, const auto& y) {
            return x.mesh.bounds().min.z() < y.mesh.bounds().min.z();
        });
    machine::ModelPart body;
    body.name = base->name;
    body.geometry = std::make_shared<const geom3d::Mesh>(base->mesh);
    const geom3d::Aabb3 box = base->mesh.bounds();
    const Vec3 onBottom(box.center().x() + 3.0, box.center().y() - 4.0, box.min.z());
    const machine::MachineModel model = machine::effectiveModel(m);
    const Vec3 bottomCentre = machine::snapOnPart(model, body, onBottom, machine::Snap::FaceCentre);
    CHECK_THAT(bottomCentre.z(), WithinAbs(box.min.z(), 1e-6));

    SetupPlacement p;
    p.carrier = "C";
    p.target = machine::snapOnPart(model, partNamed(m, "zero-point plate"), Vec3(0, 10, 50),
                                   machine::Snap::FaceCentre);
    p.workPoint = setup.wcs.toParent() * bottomCentre;
    ::ocam::test::edit(doc).modify("place",
                                   [&](Project& pr) { pr.findSetup(setupId)->placement = p; });
    const machine::WorkMount mount = workMount(*doc.project().findSetup(setupId), m);
    CHECK(near(mount.wcs * bottomCentre, Vec3(0, 0, 50)));

    // The work, vise and all, sits on the plate in the simulation.
    CancelToken cancel;
    NullProgress progress;
    SimulationOptions options;
    options.resolution = 1.0;
    options.compare = false;
    const SetupSimulation sim = simulateSetup(doc, setupId, options, cancel, progress);
    REQUIRE_FALSE(sim.operations.empty());
    for (const auto& op : sim.operations) {
        INFO(op.name << ": " << op.error);
        CHECK(op.error.empty());
        REQUIRE(op.mount);
        CHECK(near(op.mount->wcs * bottomCentre, Vec3(0, 0, 50)));
    }
}

TEST_CASE("the workholding's mount datum snapped onto the machine", "[document][placement]") {
    // The vise placed by its mount datum (its base's bottom centre) on the zero-point plate:
    // the vise stays there whatever the stock, the stock, part and WCS follow (DL-0035).
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "vise_project.ocam");
    const machine::Machine m = trunnionWithPlate();
    const Uuid setupId = doc.project().setups.front().id;
    const machine::MachineModel model = machine::effectiveModel(m);
    const Vec3 plateTop = machine::snapOnPart(model, partNamed(m, "zero-point plate"),
                                              Vec3(0, 10, 50), machine::Snap::FaceCentre);
    ::ocam::test::edit(doc).modify("machine", [&](Project& p) {
        p.machines.push_back(m);
        Setup& s = *p.findSetup(setupId);
        s.machine = m.id;
        SetupPlacement placement;
        placement.carrier = "C";
        placement.target = plateTop;
        placement.mountPoint = MountPoint::WorkholdingDatum;
        s.placement = placement;
    });
    auto mountOfVise = [&] {
        const Setup& s = *doc.project().findSetup(setupId);
        const auto pose = setupWorkholdingPose(doc, s);
        REQUIRE(pose);
        const machine::WorkMount mount = workMount(withPlacedWorkholding(doc, s), m);
        return std::pair{mount.wcs * pose->mount, mount};
    };
    const auto [vise, mount] = mountOfVise();
    CHECK(near(vise, plateTop));
    // A wider stock: the vise's mount stays on the plate, the WCS moves.
    ::ocam::test::edit(doc).modify(
        "wider", [&](Project& p) { p.findSetup(setupId)->stock.offsetSide = 6.0; });
    const auto [vise2, mount2] = mountOfVise();
    CHECK(near(vise2, plateTop));
    CHECK_FALSE(near(mount2.wcs.translation(), mount.wcs.translation()));

    // The simulation and the post use the same mount.
    CancelToken cancel;
    NullProgress progress;
    SimulationOptions options;
    options.resolution = 1.0;
    options.compare = false;
    const SetupSimulation sim = simulateSetup(doc, setupId, options, cancel, progress);
    REQUIRE_FALSE(sim.operations.empty());
    for (const auto& op : sim.operations) {
        INFO(op.name << ": " << op.error);
        CHECK(op.error.empty());
        REQUIRE(op.mount);
        CHECK(op.mount->wcs.isApprox(mount2.wcs, 1e-9));
    }
    // Without a workholding the placement cannot sit on it.
    ::ocam::test::edit(doc).modify("no vise",
                                   [&](Project& p) { p.findSetup(setupId)->workholding.reset(); });
    CHECK_THROWS_WITH(withPlacedWorkholding(doc, *doc.project().findSetup(setupId)),
                      ContainsSubstring("workholding"));
}

TEST_CASE("a placement seats the work on the face it is put on", "[document][placement]") {
    // DL-0102: the work's up turned out of the face, whatever the face; the rotation typed on
    // top spins it about that up, so the work stays on the face.
    for (const Vec3& normal : {Vec3(0, 0, 1), Vec3(1, 0, 0), Vec3(0, -1, 0), Vec3(0, 0, -1),
                               Vec3(1, 1, 1).normalized()}) {
        SetupPlacement p;
        p.seat = seatAngles(Vec3::UnitZ(), normal);
        INFO("normal " << normal.transpose());
        CHECK(near(placementTurn(p) * Vec3::UnitZ(), normal, 1e-9));
        p.rotation = Vec3(0, 0, 35);
        CHECK(near(placementTurn(p) * Vec3::UnitZ(), normal, 1e-9));
    }
    CHECK(seatAngles(Vec3::UnitZ(), Vec3::UnitZ()) == Vec3::Zero());
    CHECK(near(seatAngles(Vec3::UnitZ(), Vec3::UnitX()), Vec3(0, 90, 0), 1e-9));
}

TEST_CASE("a placement dragged on the machine", "[document][placement]") {
    // DL-0102: a drag of the handle moves the work by exactly the drag; the offset and the
    // rotation (relative to the seat) take it.
    Setup setup;
    setup.wcs.origin = Vec3(5, -3, 2);
    SetupPlacement p;
    p.target = Vec3(-180, 10, 40);
    p.offset = Vec3(1, 2, 3);
    p.seat = seatAngles(Vec3::UnitZ(), Vec3::UnitX());
    p.rotation = Vec3(0, 0, 20);
    const Vec3 handle = p.target + p.offset;
    const Transform3 drags[] = {
        Transform3(Eigen::Translation3d(12, -4, 7)),
        Transform3(Eigen::Translation3d(handle) *
                   Eigen::AngleAxisd(degToRad(30.0), placementTurn(p) * Vec3::UnitZ()) *
                   Eigen::Translation3d(-handle)),
        Transform3(Eigen::Translation3d(handle + Vec3(0, 5, 0)) *
                   Eigen::AngleAxisd(degToRad(-75.0), Vec3(1, 2, -1).normalized()) *
                   Eigen::Translation3d(-handle)),
    };
    for (const Transform3& move : drags) {
        const SetupPlacement moved = movedPlacement(p, move);
        CHECK(moved.seat == p.seat);
        CHECK(moved.target == p.target);
        CHECK(
            (projectOnMachine(setup, moved).matrix() - (move * projectOnMachine(setup, p)).matrix())
                .norm() < 1e-9);
    }
    // Turned about the work's up: only the typed spin about Z changes.
    const SetupPlacement spun = movedPlacement(p, drags[1]);
    CHECK(near(spun.rotation, Vec3(0, 0, 50), 1e-9));
    CHECK(near(spun.offset, p.offset, 1e-9));
    // The angles round-trip.
    for (const Vec3& a : {Vec3(10, 20, 30), Vec3(-45, 0, 170), Vec3(0, 0, -90)}) {
        CHECK(near(turnAngles(turnOf(a)), a, 1e-9));
    }
}

TEST_CASE("the vise mounted on a 4th axis's faceplate by a point of its box",
          "[document][placement]") {
    // DL-0102: the vise of vise_project seated on the faceplate (its face at x = -180, facing
    // +X) by the bottom centre of the box of the workholding: the vise stands out of the
    // faceplate along +X, centred on the A axis, nothing behind the face.
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "vise_project.ocam");
    const machine::Machine m = fourthAxisWithFaceplate();
    const Uuid setupId = doc.project().setups.front().id;
    ::ocam::test::edit(doc).modify("machine", [&](Project& p) {
        p.machines.push_back(m);
        Setup& s = *p.findSetup(setupId);
        s.machine = m.id;
        SetupPlacement placement;
        placement.carrier = "A";
        placement.target = Vec3(-180, 0, 0);
        placement.mountPoint = MountPoint::WorkholdingBox;
        placement.mountBox = {1, 1, 0};
        placement.seat = seatAngles(s.wcs.toParent().linear() * Vec3::UnitZ(), Vec3::UnitX());
        s.placement = placement;
    });
    auto boxOnMachine = [&](bool stock) {
        const Setup& s = *doc.project().findSetup(setupId);
        const machine::WorkMount mount = workMount(withPlacedWorkholding(doc, s), m);
        geom3d::Aabb3 box;
        if (stock) {
            const auto mesh = stockMeshInWcs(doc, s);
            REQUIRE(mesh);
            for (const Vec3& v : mesh->vertices) {
                box.extend(mount.wcs * v);
            }
            return box;
        }
        const auto pose = setupWorkholdingPose(doc, s);
        REQUIRE(pose);
        for (const PosedPart& part : pose->parts) {
            const cad::Model* model = posedPartModel(doc, part);
            REQUIRE(model);
            const geom3d::Aabb3 local = model->info().bounds;
            for (int c = 0; c < 8; ++c) {
                box.extend(mount.wcs * part.toWcs *
                           Vec3((c & 1) ? local.max.x() : local.min.x(),
                                (c & 2) ? local.max.y() : local.min.y(),
                                (c & 4) ? local.max.z() : local.min.z()));
            }
        }
        return box;
    };
    const geom3d::Aabb3 vise = boxOnMachine(false);
    CHECK_THAT(vise.min.x(), WithinAbs(-180.0, 1e-6));
    CHECK_THAT(0.5 * (vise.min.y() + vise.max.y()), WithinAbs(0.0, 1e-6));
    CHECK_THAT(0.5 * (vise.min.z() + vise.max.z()), WithinAbs(0.0, 1e-6));
    CHECK(placementProblem(*doc.project().findSetup(setupId), m).empty());
    CHECK(workMount(*doc.project().findSetup(setupId), m).carrier == "A");

    // By the stock's box: the stock's bottom centre on the face instead.
    ::ocam::test::edit(doc).modify("stock box", [&](Project& p) {
        p.findSetup(setupId)->placement->mountPoint = MountPoint::StockBox;
    });
    const geom3d::Aabb3 stock = boxOnMachine(true);
    CHECK_THAT(stock.min.x(), WithinAbs(-180.0, 1e-6));
    CHECK_THAT(0.5 * (stock.min.y() + stock.max.y()), WithinAbs(0.0, 1e-6));
    CHECK_THAT(0.5 * (stock.min.z() + stock.max.z()), WithinAbs(0.0, 1e-6));
}

namespace {

/// The stages a post reports, in order (each once in a row).
class RecordedStages final : public ProgressSink {
public:
    void report(double /*fraction*/, std::string_view stage) override {
        const std::scoped_lock lock(mutex_);
        if (!stage.empty() && (stages_.empty() || stages_.back() != stage)) {
            stages_.emplace_back(stage);
        }
    }
    std::vector<std::string> take() {
        const std::scoped_lock lock(mutex_);
        return std::exchange(stages_, {});
    }

private:
    std::mutex mutex_;
    std::vector<std::string> stages_;
};

bool anyStarts(const std::vector<std::string>& stages, std::string_view prefix) {
    return std::ranges::any_of(stages, [&](const std::string& s) { return s.starts_with(prefix); });
}

} // namespace

TEST_CASE("posting reuses the toolpaths shown, in a setup placed by a point of its stock",
          "[document][placement][post]") {
    // #268: the post looked toolpaths up with the setup as placed on the machine, whose mount
    // point is worked out from the stock; an operation with a tool orientation has the placement
    // in its key, so every post generated it again.
    Block b(fourthAxisWithFaceplate());
    const machine::MachineModel model = machine::effectiveModel(b.machine());
    SetupPlacement p;
    p.target = machine::snapOnPart(model, partNamed(b.machine(), "faceplate"), Vec3(-180, 30, -40),
                                   machine::Snap::AxisOnFace);
    p.carrier = "A";
    p.mountPoint = MountPoint::StockBox;
    p.mountBox = {0, 1, 1}; // the stock's left end, centred on the axis
    b.place(p);
    REQUIRE(b.setup().placement->resolvedFromWork());
    REQUIRE(b.setup().operations.at(1).orientation);
    REQUIRE(placementProblem(b.setup(), b.machine()).empty());

    // The view generates every toolpath (with the setup as the document has it).
    for (const Operation& op : b.setup().operations) {
        (void)cachedToolpath(b.doc, b.setup(), op, b.cancel, b.progress);
    }
    const std::size_t generated = b.doc.toolpathCache().size();
    REQUIRE(generated == 2);

    // Posting twice generates nothing: the cache gains no toolpath, and the progress says it
    // solves and posts each one, never that it generates one.
    RecordedStages stages;
    for (int post = 1; post <= 2; ++post) {
        INFO("post " << post);
        const PostOutput out =
            postSetup(b.doc, b.setupId, b.machine(), defaultPostFor(b.machine()), b.cancel, stages);
        INFO((out.errors.empty() ? std::string() : out.errors.front()));
        REQUIRE(out.ok());
        CHECK(b.doc.toolpathCache().size() == generated);
        const std::vector<std::string> said = stages.take();
        CHECK_FALSE(anyStarts(said, "Generating"));
        CHECK(std::ranges::find(said, "Solving front") != said.end());
        CHECK(anyStarts(said, "Posting with"));
        CHECK(out.program.operations.size() == 2);
    }

    // A snapshot (the GUI's and the agent's post) shares the cache.
    const Document snapshot = b.doc.snapshot();
    REQUIRE(postSetup(snapshot, b.setupId, b.machine(), defaultPostFor(b.machine()), b.cancel,
                      stages)
                .ok());
    CHECK(b.doc.toolpathCache().size() == generated);
    CHECK_FALSE(anyStarts(stages.take(), "Generating"));

    // A toolpath that is not there yet is generated, and the progress says so.
    b.doc.toolpathCache().forget(b.setup().operations.at(1).id);
    REQUIRE(postSetup(b.doc, b.setupId, b.machine(), defaultPostFor(b.machine()), b.cancel, stages)
                .ok());
    const std::vector<std::string> said = stages.take();
    CHECK(std::ranges::find(said, "Generating front") != said.end());
    CHECK_FALSE(std::ranges::find(said, "Generating top") != said.end());
    CHECK(b.doc.toolpathCache().size() == generated);
}
