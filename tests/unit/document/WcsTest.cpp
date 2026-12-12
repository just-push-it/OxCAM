// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A setup's WCS from the setup page's choices (DL-0038): the part orientation, the origin from a
// box or a picked point with an offset, kept there by Document::modify; box stock by size.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);

bool near(const Vec3& a, const Vec3& b, double tol = 1e-6) {
    return (a - b).norm() < tol;
}

AxisPick pickAlong(const Vec3& direction, bool flip = false) {
    return AxisPick{"test", std::nullopt, direction.normalized(), flip};
}

/// A model's first sub-shape of `type` whose exact geometry satisfies `wanted`.
template <typename Fn>
ShapeRef shapeOn(const Document& doc, const Uuid& model, cad::SubShapeType type, Fn&& wanted) {
    const cad::Model& m = *doc.model(model);
    for (int i = 1; i <= cad::subShapeCount(m, type); ++i) {
        if (wanted(cad::subShapeGeometry(m, type, i))) {
            return {model, type, i, cad::signatureOf(m, type, i)};
        }
    }
    FAIL("no such sub-shape");
    return {};
}

} // namespace

TEST_CASE("part orientation: the part's own axes, or X (or Y) and Z from picks",
          "[document][wcs]") {
    Frame current;
    current.origin = Vec3(1, 2, 3);
    current.zAxis = Vec3::UnitY();
    current.xAxis = Vec3::UnitX();
    WcsOrientation o;
    Frame f = orientedAxes(o, current);
    CHECK(near(f.zAxis, Vec3::UnitZ()));
    CHECK(near(f.xAxis, Vec3::UnitX()));
    CHECK(near(f.origin, current.origin));

    // X and Z: Z as picked, X made square to it; flips reverse each.
    o.mode = OrientationMode::XZ;
    o.z = pickAlong(-Vec3::UnitZ());
    o.first = pickAlong(Vec3(1, 0, 0.3));
    f = orientedAxes(o, current);
    CHECK(near(f.zAxis, -Vec3::UnitZ()));
    CHECK(near(f.xAxis, Vec3::UnitX()));
    o.z->flip = true;
    o.first->flip = true;
    f = orientedAxes(o, current);
    CHECK(near(f.zAxis, Vec3::UnitZ()));
    CHECK(near(f.xAxis, -Vec3::UnitX()));

    // Y and Z: Y as picked (square to Z), X = Y x Z.
    o = {};
    o.mode = OrientationMode::YZ;
    o.z = pickAlong(Vec3::UnitX());
    o.first = pickAlong(Vec3::UnitZ());
    f = orientedAxes(o, current);
    CHECK(near(f.zAxis, Vec3::UnitX()));
    CHECK(near(f.yAxis(), Vec3::UnitZ()));
    CHECK(near(f.xAxis, Vec3::UnitY()));

    // Only Z picked so far: X stays as far as it can.
    o = {};
    o.mode = OrientationMode::XZ;
    o.z = pickAlong(Vec3::UnitZ());
    f = orientedAxes(o, current);
    CHECK(near(f.xAxis, Vec3::UnitX()));

    // Parallel picks are refused.
    o.first = pickAlong(Vec3::UnitZ());
    CHECK_THROWS_WITH(orientedAxes(o, current), ContainsSubstring("parallel"));
}

TEST_CASE("the WCS origin from the stock, the part or a picked point, with an offset",
          "[document][wcs]") {
    using namespace fixtures::block_pocket;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    const Uuid id = ::ocam::test::edit(doc).addSetup(model);
    auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(id);
    };

    // A new setup: the part's own axes, the origin at the stock box's top front left corner.
    REQUIRE(setup().originFrom);
    REQUIRE(setup().orientation);
    CHECK(near(setup().wcs.origin, Vec3(-1, -1, kHeight + 1)));
    // Kept there: a larger stock moves it.
    ::ocam::test::edit(doc).modify("wider",
                                   [&](Project& p) { p.findSetup(id)->stock.offsetSide = 5.0; });
    CHECK(near(setup().wcs.origin, Vec3(-5, -5, kHeight + 1)));

    // The part box's top centre, then offset along the WCS axes.
    ::ocam::test::edit(doc).modify("part box", [&](Project& p) {
        WcsOrigin o;
        o.from = OriginFrom::PartBox;
        o.box = {1, 1, 2};
        p.findSetup(id)->originFrom = o;
    });
    CHECK(near(setup().wcs.origin, Vec3(kLength / 2, kWidth / 2, kHeight)));
    ::ocam::test::edit(doc).modify(
        "offset", [&](Project& p) { p.findSetup(id)->originFrom->offset = Vec3(1, 2, 3); });
    CHECK(near(setup().wcs.origin, Vec3(kLength / 2 + 1, kWidth / 2 + 2, kHeight + 3)));

    // Turned over (Z down, X along the part's X): the box point and the offset along the new
    // axes: the top centre is now the part's bottom, the offset's Z goes down.
    ::ocam::test::edit(doc).modify("turn over", [&](Project& p) {
        Setup& s = *p.findSetup(id);
        WcsOrientation o;
        o.mode = OrientationMode::XZ;
        o.z = pickAlong(-Vec3::UnitZ());
        o.first = pickAlong(Vec3::UnitX());
        const Frame f = orientedAxes(o, s.wcs);
        s.wcs.xAxis = f.xAxis;
        s.wcs.zAxis = f.zAxis;
        s.orientation = o;
    });
    CHECK(near(setup().wcs.origin, Vec3(kLength / 2 + 1, kWidth / 2 - 2, -3)));

    // A picked point: the pocket's floor (a face's centre), a corner (a vertex).
    ::ocam::test::edit(doc).modify("upright", [&](Project& p) {
        Setup& s = *p.findSetup(id);
        s.orientation = WcsOrientation{};
        s.wcs.xAxis = Vec3::UnitX();
        s.wcs.zAxis = Vec3::UnitZ();
    });
    const ShapeRef floor = shapeOn(doc, model, cad::SubShapeType::Face, [&](const auto& g) {
        return g.kind == cad::SubShapeGeometry::Kind::Plane &&
               g.direction.isApprox(Vec3::UnitZ()) &&
               std::abs(g.point.z() - (kHeight - kPocketDepth)) < 1e-6;
    });
    ::ocam::test::edit(doc).modify("floor", [&](Project& p) {
        WcsOrigin o;
        o.from = OriginFrom::Point;
        o.point = floor;
        p.findSetup(id)->originFrom = o;
    });
    CHECK(near(
        setup().wcs.origin,
        Vec3(kPocketX + kPocketLength / 2, kPocketY + kPocketWidth / 2, kHeight - kPocketDepth),
        1e-3));
    const ShapeRef corner = shapeOn(doc, model, cad::SubShapeType::Vertex, [&](const auto& g) {
        return near(g.point, Vec3(kLength, kWidth, kHeight));
    });
    ::ocam::test::edit(doc).modify(
        "corner", [&](Project& p) { p.findSetup(id)->originFrom->point = corner; });
    CHECK(near(setup().wcs.origin, Vec3(kLength, kWidth, kHeight)));

    // Saved and read back.
    const Project back = projectFromJson(toJson(doc.project()));
    CHECK(back.findSetup(id)->originFrom == setup().originFrom);
    CHECK(back.findSetup(id)->orientation == setup().orientation);

    // A point origin with no point is reported; no fixture to measure from leaves it in place.
    Project wrong = doc.project();
    wrong.findSetup(id)->originFrom->point.reset();
    const auto issues = wrong.validate();
    CHECK(std::any_of(issues.begin(), issues.end(), [](const std::string& s) {
        return s.find("pick the point") != std::string::npos;
    }));
    const Vec3 before = setup().wcs.origin;
    ::ocam::test::edit(doc).modify("fixture box", [&](Project& p) {
        p.findSetup(id)->originFrom->from = OriginFrom::FixtureBox;
    });
    CHECK(near(setup().wcs.origin, before));
    CHECK_THROWS_WITH(resolveWcsOrigin(doc, setup()), ContainsSubstring("no fixtures"));
}

TEST_CASE("a WCS origin is measured again only when what it is measured from changes (#205)",
          "[document][wcs]") {
    using namespace fixtures::block_pocket;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    const Uuid first = ::ocam::test::edit(doc).addSetup(model);
    const Uuid second = ::ocam::test::edit(doc).addSetup(model); // its stock from the first's
    const tooling::Tool tool = testing::withPreset(tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    Uuid facing;
    ::ocam::test::edit(doc).modify("facing", [&](Project& p) {
        p.tools.tools.push_back(tool);
        for (Setup& s : p.setups) {
            Operation op;
            op.name = "Face";
            op.type = "facing";
            op.toolId = tool.id;
            op.presetId = tool.presets.front().id;
            s.operations.push_back(op);
            if (s.id == first) {
                facing = op.id;
            }
        }
    });
    auto setup = [&](const Uuid& id) -> const Setup& {
        return *doc.project().findSetup(id);
    };
    REQUIRE(setup(first).originFrom);
    REQUIRE(setup(second).originFrom);
    REQUIRE(setup(second).stock.kind == StockKind::FromSetup);
    // The toolpath keys of the operations there are now.
    std::vector<Uuid> ops;
    for (const Setup& s : doc.project().setups) {
        ops.push_back(s.operations.front().id);
    }
    auto keys = [&] {
        std::vector<std::string> out;
        for (const Uuid& id : ops) {
            const Setup* owner = nullptr;
            const Operation* op = doc.project().findOperation(id, &owner);
            out.push_back(toolpathInputKey(doc, *owner, *op));
        }
        return out;
    };

    // Where measuring it again could put an origin: a rounding step away from where it is (as a
    // file read back may have it, #198). Put there as it is, not kept by an edit.
    Project rounded = doc.project();
    for (Setup& s : rounded.setups) {
        s.wcs.origin += Vec3(3e-14, 0.0, -3e-14);
    }
    ::ocam::test::edit(doc).putProject(rounded);
    const Vec3 firstAt = setup(first).wcs.origin;
    const Vec3 secondAt = setup(second).wcs.origin;
    REQUIRE(keys().size() == 2);

    // Edits that do not change what an origin is measured from leave it exactly where it is.
    // Those that are not in the toolpath keys either leave every key as it was: a name is in
    // them, an operation added to the first setup is in the second's (its stock goes on from it).
    struct Edit {
        std::string label;
        bool keysKept;
        std::function<void(Project&)> change;
    };
    const std::vector<Edit> unrelated = {
        {"project name", true,
         [&](Project& p) {
             p.name = "Renamed";
         }},
        {"notes", true,
         [&](Project& p) {
             p.notes = "a note";
         }},
        {"folder", true,
         [&](Project& p) {
             OperationFolder f;
             f.name = "Roughing";
             p.findSetup(first)->folders.push_back(f);
         }},
        {"another tool", true,
         [&](Project& p) {
             p.tools.tools.push_back(
                 testing::withPreset(tooling::makeFlatEndMill(2, 10.0, 20.0, 60.0)));
         }},
        {"heights", false,
         [&](Project& p) {
             p.findSetup(first)->clearanceHeight = 25.0;
             p.findSetup(first)->retractHeight = 8.0;
         }},
        {"work offset", false,
         [&](Project& p) {
             p.findSetup(second)->workOffset = 2;
         }},
        {"model name", false,
         [&](Project& p) {
             p.models.front().name = "Block";
         }},
        {"setup name", false,
         [&](Project& p) {
             p.findSetup(first)->name = "Other";
         }},
        {"operation name", false,
         [&](Project& p) {
             p.findOperation(facing)->name = "Top";
         }},
        {"another operation", false,
         [&](Project& p) {
             Operation op = p.findSetup(first)->operations.front();
             op.id = Uuid::generate();
             op.name = "Again";
             p.findSetup(first)->operations.push_back(op);
         }},
    };
    for (const Edit& e : unrelated) {
        INFO(e.label);
        const std::vector<std::string> before = keys();
        ::ocam::test::edit(doc).modify(e.label, e.change);
        CHECK(setup(first).wcs.origin == firstAt);
        CHECK(setup(second).wcs.origin == secondAt);
        if (e.keysKept) {
            CHECK(keys() == before);
        }
    }

    // Each input moves it again: measured, not left a rounding step away.
    auto measured = [&](const Uuid& id) {
        return *resolveWcsOrigin(doc, setup(id));
    };
    SECTION("the stock, and the stock of the setups going on from it") {
        ::ocam::test::edit(doc).modify(
            "wider", [&](Project& p) { p.findSetup(first)->stock.offsetSide = 5.0; });
        CHECK(near(setup(first).wcs.origin, firstAt + Vec3(-4, -4, 0)));
        CHECK(near(setup(first).wcs.origin, measured(first), 1e-9));
        CHECK_FALSE(near(setup(second).wcs.origin, secondAt, 1e-3));
        CHECK(near(setup(second).wcs.origin, measured(second), 1e-9));
    }
    SECTION("the origin's own reference and offset") {
        ::ocam::test::edit(doc).modify(
            "offset", [&](Project& p) { p.findSetup(first)->originFrom->offset = Vec3(1, 2, 3); });
        CHECK(near(setup(first).wcs.origin, firstAt + Vec3(1, 2, 3)));
        // Measured again (its stock goes on from the first setup's), and where it was.
        CHECK(near(setup(second).wcs.origin, secondAt, 1e-9));
        ::ocam::test::edit(doc).modify("part box", [&](Project& p) {
            WcsOrigin o;
            o.from = OriginFrom::PartBox;
            o.box = {1, 1, 2};
            p.findSetup(first)->originFrom = o;
        });
        CHECK(near(setup(first).wcs.origin, Vec3(kLength / 2, kWidth / 2, kHeight)));
    }
    SECTION("the part's placement") {
        ::ocam::test::edit(doc).modify("moved", [&](Project& p) {
            for (ModelEntry& m : p.models) {
                m.placement.origin += Vec3(10, 0, 0);
            }
        });
        CHECK(near(setup(first).wcs.origin, firstAt + Vec3(10, 0, 0)));
        CHECK(near(setup(first).wcs.origin, measured(first), 1e-9));
        CHECK(near(setup(second).wcs.origin, measured(second), 1e-9));
    }
    SECTION("the WCS axes") {
        ::ocam::test::edit(doc).modify("turn over", [&](Project& p) {
            Setup& s = *p.findSetup(first);
            WcsOrientation o;
            o.mode = OrientationMode::XZ;
            o.z = pickAlong(-Vec3::UnitZ());
            o.first = pickAlong(Vec3::UnitX());
            const Frame f = orientedAxes(o, s.wcs);
            s.wcs.xAxis = f.xAxis;
            s.wcs.zAxis = f.zAxis;
            s.orientation = o;
        });
        CHECK_FALSE(near(setup(first).wcs.origin, firstAt, 1e-3));
        CHECK(near(setup(first).wcs.origin, measured(first), 1e-9));
    }
    SECTION("an origin set where it is not measured is measured again") {
        ::ocam::test::edit(doc).modify(
            "set", [&](Project& p) { p.findSetup(first)->wcs.origin.x() += 7; });
        CHECK(near(setup(first).wcs.origin, firstAt, 1e-9));
        CHECK(setup(first).wcs.origin != firstAt + Vec3(7, 0, 0));
    }
}

TEST_CASE("a lathe setup's origin follows the cuts of the setup its stock goes on from (#205)",
          "[document][wcs][lathe]") {
    // chuck_project: a shaft turned on a lathe, held in a chuck. A second side carries over what
    // the first left (DL-0044), flipped, its origin at the chuck's box: the chuck closes on the
    // carried stock, so the first side's operations are inputs of that origin.
    Document doc = Document::open(kFixtures / "chuck_project.ocam");
    const Uuid first = doc.project().setups.front().id;
    Uuid second;
    ::ocam::test::edit(doc).modify("Second side", [&](Project& p) {
        Setup two = *p.findSetup(first);
        two.id = Uuid::generate();
        two.name = "Second side";
        two.operations.clear();
        two.stock.kind = StockKind::FromSetup;
        two.stock.sourceSetup = first;
        two.wcs.origin -= 80.0 * two.wcs.zAxis;
        two.wcs.zAxis = -two.wcs.zAxis;
        WcsOrigin o;
        o.from = OriginFrom::FixtureBox;
        o.box = {1, 1, 2};
        two.originFrom = o;
        p.setups.push_back(two);
        second = two.id;
    });
    auto origin = [&] {
        return doc.project().findSetup(second)->wcs.origin;
    };
    REQUIRE(resolveWcsOrigin(doc, *doc.project().findSetup(second)));
    const Vec3 before = origin();
    // Without the first side's facing, the carried stock is longer where the chuck holds it.
    ::ocam::test::edit(doc).modify("Without facing", [&](Project& p) {
        for (Operation& op : p.findSetup(first)->operations) {
            op.enabled = op.type != "turn_face";
        }
    });
    CHECK(near(origin(), *resolveWcsOrigin(doc, *doc.project().findSetup(second)), 1e-9));
    CHECK_FALSE(near(origin(), before, 1e-6));
}

TEST_CASE("X along a picked straight edge, Z from a picked face", "[document][wcs]") {
    using namespace fixtures::block_pocket;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    const Uuid id = ::ocam::test::edit(doc).addSetup(model);
    // The block's top face, and its top edge along Y at X 0.
    const ShapeRef top = shapeOn(doc, model, cad::SubShapeType::Face, [&](const auto& g) {
        return g.kind == cad::SubShapeGeometry::Kind::Plane &&
               g.direction.isApprox(Vec3::UnitZ()) && std::abs(g.point.z() - kHeight) < 1e-6;
    });
    const ShapeRef edge = shapeOn(doc, model, cad::SubShapeType::Edge, [&](const auto& g) {
        return g.kind == cad::SubShapeGeometry::Kind::Line &&
               std::abs(std::abs(g.direction.y()) - 1.0) < 1e-9 && std::abs(g.point.x()) < 1e-6 &&
               std::abs(g.point.z() - kHeight) < 1e-6;
    });
    const Vec3 along = axisOfShape(doc, edge);
    CHECK(std::abs(along.y()) > 1.0 - 1e-9); // the edge's own direction
    ::ocam::test::edit(doc).modify("X along the edge", [&](Project& p) {
        Setup& s = *p.findSetup(id);
        WcsOrientation o;
        o.mode = OrientationMode::XZ;
        o.z = AxisPick{"top", top, axisOfShape(doc, top), false};
        o.first = AxisPick{"edge", edge, along, false};
        const Frame f = orientedAxes(o, s.wcs);
        s.wcs.xAxis = f.xAxis;
        s.wcs.zAxis = f.zAxis;
        s.orientation = o;
    });
    const Frame wcs = doc.project().findSetup(id)->wcs.normalized();
    CHECK(near(wcs.zAxis, Vec3::UnitZ()));
    CHECK(near(wcs.xAxis, along)); // parallel to the edge
}

TEST_CASE("a circle's centre, and the WCS origin at the bottom centre of the vise",
          "[document][wcs]") {
    CancelToken cancel;
    NullProgress progress;
    SECTION("circle") {
        using namespace fixtures::hole_plate;
        Document doc;
        const Uuid model =
            ::ocam::test::edit(doc).importModel(kFixtures / "hole_plate.step", cancel, progress);
        const Uuid id = ::ocam::test::edit(doc).addSetup(model);
        const ShapeRef circle = shapeOn(doc, model, cad::SubShapeType::Edge, [&](const auto& g) {
            return g.kind == cad::SubShapeGeometry::Kind::Circle &&
                   std::abs(g.radius - kThroughDiameter / 2) < 1e-6 &&
                   std::abs(g.point.z() - kThickness) < 1e-6;
        });
        ::ocam::test::edit(doc).modify("hole", [&](Project& p) {
            WcsOrigin o;
            o.from = OriginFrom::Point;
            o.point = circle;
            p.findSetup(id)->originFrom = o;
        });
        CHECK(
            near(doc.project().findSetup(id)->wcs.origin, Vec3(kThroughX, kThroughY, kThickness)));
    }
    SECTION("vise") {
        // vise_origin_project: the origin at the bottom centre of the vise's box.
        Document doc = Document::open(kFixtures / "vise_origin_project.ocam");
        const Uuid id = doc.project().setups.front().id;
        auto setup = [&]() -> const Setup& {
            return *doc.project().findSetup(id);
        };
        REQUIRE(setup().originFrom);
        CHECK(setup().originFrom->from == OriginFrom::FixtureBox);
        auto bottomCentre = [&] {
            const geom3d::Aabb3 box = originBox(doc, setup(), OriginFrom::FixtureBox);
            const Frame f = setup().wcs.normalized();
            return Vec3(box.center().x() * f.xAxis + box.center().y() * f.yAxis() +
                        box.min.z() * f.zAxis);
        };
        CHECK(near(setup().wcs.origin, bottomCentre()));
        // The vise moves around the part with a wider stock: the origin follows it, and the
        // vise's mount (its bottom centre) stays at WCS zero.
        const Vec3 before = setup().wcs.origin;
        ::ocam::test::edit(doc).modify(
            "wider stock", [&](Project& p) { p.findSetup(id)->stock.offsetSide += 5.0; });
        CHECK_FALSE(near(setup().wcs.origin, before, 1e-3));
        CHECK(near(setup().wcs.origin, bottomCentre()));
        CHECK(near(setupWorkholdingPose(doc, setup())->mount, Vec3::Zero(), 1e-6));

        // A point picked on the fixed jaw's top: the origin there.
        const WorkholdingTemplate w = doc.project().workholdings.front();
        const WorkholdingPart& jaw = w.parts[1];
        const cad::Model& jawModel = *doc.modelData(jaw.sha256);
        int top = 0;
        for (int f = 1; f <= cad::subShapeCount(jawModel, cad::SubShapeType::Face); ++f) {
            const auto g = cad::subShapeGeometry(jawModel, cad::SubShapeType::Face, f);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane &&
                g.direction.isApprox(Vec3::UnitZ())) {
                top = f;
            }
        }
        REQUIRE(top > 0);
        const WorkholdingDatum picked =
            pickedDatum("WCS pick", jaw, jawModel, cad::SubShapeType::Face, top);
        ::ocam::test::edit(doc).modify("on the jaw", [&](Project& p) {
            WcsOrigin o;
            o.from = OriginFrom::Point;
            o.workholdingPoint = picked;
            p.findSetup(id)->originFrom = o;
        });
        const WorkholdingPose pose = *setupWorkholdingPose(doc, setup());
        CHECK(near(pose.templateToWcs * picked.point, Vec3::Zero(), 1e-6));
        const Project back = projectFromJson(toJson(doc.project()));
        CHECK(back.findSetup(id)->originFrom == setup().originFrom);

        // X from an edge of the vise across the current X: only the WCS turns (DL-0103). The vise
        // stands along the stock's axes, so it stays where it is around the part, as set.
        auto partsInProject = [&] {
            std::vector<Transform3> out;
            const auto held = setupWorkholdingPose(doc, setup());
            for (const PosedPart& part : held->parts) {
                out.push_back(setup().wcs.toParent() * part.toWcs);
            }
            return out;
        };
        const std::vector<Transform3> unturned = partsInProject();
        const Frame wcs = setup().wcs.normalized();
        std::optional<Vec3> across;
        for (int e = 1; e <= cad::subShapeCount(jawModel, cad::SubShapeType::Edge) && !across;
             ++e) {
            if (cad::subShapeGeometry(jawModel, cad::SubShapeType::Edge, e).kind !=
                cad::SubShapeGeometry::Kind::Line) {
                continue;
            }
            const Vec3 d =
                workholdingPoint(doc, setup(),
                                 pickedDatum("e", jaw, jawModel, cad::SubShapeType::Edge, e))
                    .direction;
            if (std::abs(d.dot(wcs.xAxis)) < 1e-9 && std::abs(d.dot(wcs.zAxis)) < 1e-9) {
                across = d;
            }
        }
        REQUIRE(across);
        const int rotation = setup().workholding->rotation;
        ::ocam::test::edit(doc).modify("X along the vise", [&](Project& p) {
            WcsOrientation o;
            o.mode = OrientationMode::XZ;
            o.z = AxisPick{"top", std::nullopt, wcs.zAxis, false};
            o.first = AxisPick{"jaw edge", std::nullopt, *across, false};
            setOrientation(*p.findSetup(id), o);
        });
        CHECK(near(setup().wcs.normalized().xAxis, *across));
        CHECK(setup().workholding->rotation == rotation);
        const std::vector<Transform3> after = partsInProject();
        REQUIRE(after.size() == unturned.size());
        for (std::size_t i = 0; i < after.size(); ++i) {
            CHECK(after[i].isApprox(unturned[i], 1e-9));
        }
        // Z along the jaws tilts the WCS, and still moves nothing.
        const StockShape stock = *doc.stockShape(id);
        ::ocam::test::edit(doc).modify("Z along the vise", [&](Project& p) {
            WcsOrientation o = *p.findSetup(id)->orientation;
            o.z = AxisPick{"jaw edge", std::nullopt, *across, false};
            o.first = AxisPick{"top", std::nullopt, wcs.zAxis, false};
            setOrientation(*p.findSetup(id), o);
        });
        CHECK(near(setup().wcs.normalized().zAxis, *across));
        CHECK(*doc.stockShape(id) == stock);
        const std::vector<Transform3> tilted = partsInProject();
        for (std::size_t i = 0; i < tilted.size(); ++i) {
            CHECK(tilted[i].isApprox(unturned[i], 1e-9));
        }
    }
}

TEST_CASE("box stock by size, centred on the part, nudged", "[document][wcs][stock]") {
    using namespace fixtures::block_pocket;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    const Uuid id = ::ocam::test::edit(doc).addSetup(model);
    ::ocam::test::edit(doc).modify("box", [&](Project& p) {
        Stock& st = p.findSetup(id)->stock;
        st.kind = StockKind::Box;
        st.size = StockSize::Fixed;
        st.boxSize = Vec3(110, 70, 40);
        st.position = {};
    });
    geom3d::Aabb3 b = doc.stockShape(id)->bounds();
    CHECK(near(b.min, Vec3(-5, -5, -5)));
    CHECK(near(b.max, Vec3(105, 65, 35)));
    // Nudged: more stock on top, the part's bottom 1 mm up from the stock's.
    ::ocam::test::edit(doc).modify("nudge", [&](Project& p) {
        Stock& st = p.findSetup(id)->stock;
        st.position[0] = {StockSide::Centre, 2.0};
        st.position[2] = {StockSide::Min, 1.0};
    });
    b = doc.stockShape(id)->bounds();
    CHECK(near(b.min, Vec3(-3, -5, -1)));
    CHECK(near(b.max, Vec3(107, 65, 39)));
    // The WCS origin (the stock box's top front left) follows it.
    CHECK(near(doc.project().findSetup(id)->wcs.origin, Vec3(-3, -5, 39)));
    // Saved and read back; a box of an earlier version (corners) still resolves as it was.
    const Project back = projectFromJson(toJson(doc.project()));
    CHECK(back.findSetup(id)->stock == doc.project().findSetup(id)->stock);
    ::ocam::test::edit(doc).modify("corners", [&](Project& p) {
        Stock& st = p.findSetup(id)->stock;
        st.boxCorners = {Vec3(0, 0, 0), Vec3(10, 20, 30)};
    });
    b = doc.stockShape(id)->bounds();
    CHECK(near(b.max, Vec3(10, 20, 30)));
    // A size that is zero on one axis is reported.
    Project wrong = doc.project();
    wrong.findSetup(id)->stock.boxCorners.reset();
    wrong.findSetup(id)->stock.boxSize = Vec3(10, 0, 10);
    CHECK_FALSE(wrong.validate().empty());
}

TEST_CASE("a WCS origin on the workholding written before origin_from opens",
          "[document][wcs][io]") {
    Document doc = Document::open(kFixtures / "vise_project.ocam");
    Json j = toJson(doc.project());
    Json& setup = j.at("setups").at(0);
    setup.erase("origin_from");
    WorkholdingDatum mount;
    mount.name = "WCS origin";
    mount.kind = DatumKind::Offset;
    mount.from = doc.project().workholdings.front().mount;
    setup["workholding"]["origin"] = toJson(mount);
    const Project p = projectFromJson(j);
    REQUIRE(p.setups.front().originFrom);
    CHECK(p.setups.front().originFrom->from == OriginFrom::Point);
    REQUIRE(p.setups.front().originFrom->workholdingPoint);
    CHECK(p.setups.front().originFrom->workholdingPoint->from == mount.from);
}

TEST_CASE("Flip on an axis with no pick keeps its line, reversed, once (#161)",
          "[document][wcs][wcs-change]") {
    Setup setup;
    const Frame& current = setup.wcs;
    auto axesOf = [](const Frame& f) {
        const Frame n = f.normalized();
        return std::array<Vec3, 3>{n.xAxis, n.yAxis(), n.zAxis};
    };
    // The axes as setOrientation works them out from the WCS as it is; `o` as it stores it.
    auto apply = [&](WcsOrientation& o) {
        setOrientation(setup, o);
        o = *setup.orientation;
        return axesOf(setup.wcs);
    };

    SECTION("XZ with only X picked: Flip Z reverses Z and Y and keeps X") {
        WcsOrientation o;
        o.mode = OrientationMode::XZ;
        o.first = pickAlong(Vec3::UnitY());
        const auto before = apply(o);
        CHECK(near(before[0], Vec3::UnitY()));
        o = flipAxis(o, OrientationAxis::Z, true, current);
        REQUIRE(o.z);
        CHECK(o.z->current);
        CHECK(o.z->flip);
        CHECK_FALSE(o.z->shape);
        CHECK(o.z->label == "Current Z (flipped)");
        auto flipped = apply(o);
        CHECK(near(flipped[0], before[0]));
        CHECK(near(flipped[1], -before[1]));
        CHECK(near(flipped[2], -before[2]));
        // Worked out again (another edit), it is not flipped again.
        CHECK(apply(o) == flipped);
        CHECK(apply(o) == flipped);
        // Setting the same flip again changes nothing.
        CHECK(flipAxis(o, OrientationAxis::Z, true, current) == o);

        SECTION("unflipping restores the axes") {
            o = flipAxis(o, OrientationAxis::Z, false, current);
            CHECK(apply(o) == before);
            CHECK_FALSE(o.z); // no pick again
            CHECK(apply(o) == before);
        }
        SECTION("picking Z afterwards keeps the flip") {
            // As the setup page's pick does: the flip box's state goes to the new pick.
            const bool flip = o.z && o.z->flip;
            o.z = pickAlong(Vec3::UnitX(), flip);
            const auto picked = apply(o);
            CHECK(near(picked[2], -Vec3::UnitX()));
            CHECK_FALSE(o.z->current);
            // Unflipping a picked axis clears only its flip.
            o = flipAxis(o, OrientationAxis::Z, false, current);
            REQUIRE(o.z);
            CHECK_FALSE(o.z->flip);
            CHECK(near(apply(o)[2], Vec3::UnitX()));
        }
        SECTION("picking X again keeps Z flipped") {
            o.first = pickAlong(Vec3(1, 1, 0));
            const auto again = apply(o);
            CHECK(near(again[2], -Vec3::UnitZ()));
            CHECK(near(again[0], Vec3(1, 1, 0).normalized()));
        }
    }
    SECTION("YZ with only Z picked: Flip Y reverses Y and keeps Z") {
        WcsOrientation o;
        o.mode = OrientationMode::YZ;
        o.z = pickAlong(Vec3::UnitX());
        const auto before = apply(o);
        o = flipAxis(o, OrientationAxis::First, true, current);
        REQUIRE(o.first);
        CHECK(o.first->label == "Current Y (flipped)");
        const auto flipped = apply(o);
        CHECK(near(flipped[1], -before[1]));
        CHECK(near(flipped[2], before[2]));
        CHECK(near(flipped[0], -before[0]));
        CHECK(apply(o) == flipped);
    }
    SECTION("XZ with nothing picked: Flip X keeps Z") {
        WcsOrientation o;
        o.mode = OrientationMode::XZ;
        const auto before = apply(o);
        o = flipAxis(o, OrientationAxis::First, true, current);
        const auto flipped = apply(o);
        CHECK(near(flipped[0], -before[0]));
        CHECK(near(flipped[2], before[2]));
        CHECK(apply(o) == flipped);
    }
    SECTION("the part's own axes have nothing to flip") {
        const WcsOrientation o;
        CHECK(flipAxis(o, OrientationAxis::Z, true, current) == o);
    }
}

TEST_CASE("an axis flipped with no pick stays flipped through other edits and saving (#161)",
          "[document][wcs][wcs-change]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    const Uuid id = ::ocam::test::edit(doc).addSetup(model);
    auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(id);
    };
    auto axes = [&](const Frame& frame) {
        const Frame f = frame.normalized();
        return std::array<Vec3, 3>{f.xAxis, f.yAxis(), f.zAxis};
    };

    SECTION("WCS axes") {
        ::ocam::test::edit(doc).modify("XZ", [&](Project& p) {
            WcsOrientation o;
            o.mode = OrientationMode::XZ;
            o.first = pickAlong(Vec3::UnitY());
            setOrientation(*p.findSetup(id), o);
        });
        const auto before = axes(setup().wcs);
        ::ocam::test::edit(doc).modify("flip Z", [&](Project& p) {
            Setup& s = *p.findSetup(id);
            setOrientation(s, flipAxis(*s.orientation, OrientationAxis::Z, true, s.wcs));
        });
        const auto flipped = axes(setup().wcs);
        CHECK(near(flipped[0], before[0]));
        CHECK(near(flipped[1], -before[1]));
        CHECK(near(flipped[2], -before[2]));

        // The origin, the stock and the other pick: Z stays flipped.
        ::ocam::test::edit(doc).modify(
            "origin", [&](Project& p) { p.findSetup(id)->originFrom->offset = Vec3(1, 2, 3); });
        ::ocam::test::edit(doc).modify(
            "stock", [&](Project& p) { p.findSetup(id)->stock.offsetSide += 5.0; });
        CHECK(axes(setup().wcs) == flipped);
        ::ocam::test::edit(doc).modify("X again", [&](Project& p) {
            Setup& s = *p.findSetup(id);
            WcsOrientation o = *s.orientation;
            o.first = pickAlong(Vec3::UnitY());
            setOrientation(s, o);
        });
        CHECK(near(axes(setup().wcs)[2], flipped[2]));
        CHECK(near(axes(setup().wcs)[0], flipped[0]));

        // Saved and read again (the schema checked): the same.
        const Project back = projectFromJson(toJson(doc.project()));
        CHECK(back.findSetup(id)->orientation == setup().orientation);
        REQUIRE(back.findSetup(id)->orientation->z);
        CHECK(back.findSetup(id)->orientation->z->current);

        // Unflipped: the axes are back.
        ::ocam::test::edit(doc).modify("unflip Z", [&](Project& p) {
            Setup& s = *p.findSetup(id);
            setOrientation(s, flipAxis(*s.orientation, OrientationAxis::Z, false, s.wcs));
        });
        CHECK_FALSE(setup().orientation->z);
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(near(axes(setup().wcs)[k], before[k]));
        }
    }
    SECTION("stock axes") {
        REQUIRE(setup().stockAxes);
        auto stockFrame = [&] {
            const Mat3 m = stockAxesOf(setup());
            Frame f;
            f.xAxis = m.col(0);
            f.zAxis = m.col(2);
            return f;
        };
        ::ocam::test::edit(doc).modify("XZ", [&](Project& p) {
            WcsOrientation o;
            o.mode = OrientationMode::XZ;
            setStockOrientation(*p.findSetup(id), o);
        });
        const auto before = axes(stockFrame());
        ::ocam::test::edit(doc).modify("flip Z", [&](Project& p) {
            Setup& s = *p.findSetup(id);
            Frame current;
            current.xAxis = s.stockAxes->x;
            current.zAxis = s.stockAxes->z;
            setStockOrientation(s, flipAxis(*s.stockAxes->from, OrientationAxis::Z, true, current));
        });
        const auto flipped = axes(stockFrame());
        CHECK(near(flipped[0], before[0]));
        CHECK(near(flipped[1], -before[1]));
        CHECK(near(flipped[2], -before[2]));
        REQUIRE(setup().stockAxes->from->z);
        CHECK(setup().stockAxes->from->z->current);
        ::ocam::test::edit(doc).modify(
            "stock", [&](Project& p) { p.findSetup(id)->stock.offsetSide += 5.0; });
        ::ocam::test::edit(doc).modify(
            "origin", [&](Project& p) { p.findSetup(id)->originFrom->offset = Vec3(1, 2, 3); });
        CHECK(axes(stockFrame()) == flipped);
        ::ocam::test::edit(doc).modify("unflip Z", [&](Project& p) {
            Setup& s = *p.findSetup(id);
            setStockOrientation(s,
                                flipAxis(*s.stockAxes->from, OrientationAxis::Z, false, Frame{}));
        });
        CHECK_FALSE(setup().stockAxes->from->z);
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(near(axes(stockFrame())[k], before[k]));
        }
        // A pick with no shape that is not a flip of the current axis (on the workholding) is
        // still refused.
        Setup s = setup();
        WcsOrientation o = *s.stockAxes->from;
        o.z = pickAlong(Vec3::UnitZ());
        CHECK_THROWS_WITH(setStockOrientation(s, o), ContainsSubstring("part or a fixture"));
    }
}

TEST_CASE("axis picks written before Flip without a pick open as picks (#161)",
          "[document][wcs][io]") {
    const Json j = Json::parse(R"({"label": "Face of 'part'", "direction": [0, 0, 1],
                                   "flip": true})");
    WcsOrientation o;
    o.mode = OrientationMode::XZ;
    o.z = AxisPick{"Face of 'part'", std::nullopt, Vec3::UnitZ(), true};
    Json oj = {{"mode", "xz"}, {"z", j}};
    // Round trip through a setup: no "current" written for a pick, none read.
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    ::ocam::test::edit(doc).addSetup(model);
    Json pj = toJson(doc.project());
    pj.at("setups").at(0)["orientation"] = oj;
    const Project p = projectFromJson(pj);
    REQUIRE(p.setups.front().orientation);
    CHECK(*p.setups.front().orientation == o);
    CHECK_FALSE(toJson(p).at("setups").at(0).at("orientation").at("z").contains("current"));
}
