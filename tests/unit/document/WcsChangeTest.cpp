// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A change of a setup's WCS moves nothing physical (DL-0103, issue #70): the stock, the
// workholding and the placement on the machine stay where they are in the project, and their
// values are re-expressed in the new WCS.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Stock.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);

bool near(const Vec3& a, const Vec3& b, double tol = 1e-6) {
    return (a - b).norm() < tol;
}

/// Every point of `p` is one of `q`'s and the other way.
template <typename A, typename B> bool samePoints(const A& p, const B& q) {
    auto within = [](const auto& x, const auto& y) {
        for (const Vec3& v : x) {
            bool found = false;
            for (const Vec3& w : y) {
                found = found || near(v, w);
            }
            if (!found) {
                return false;
            }
        }
        return true;
    };
    return within(p, q) && within(q, p);
}

/// What a setup holds where it is in the project: its stock's corners (a bar's ends and
/// diameter), its workholding's bodies and the project's place on the machine.
struct Physical {
    StockShape stock;
    std::vector<Transform3> holding;
    Transform3 onMachine = Transform3::Identity();
};

Physical physical(const Document& doc, const Uuid& id) {
    const Setup& s = *doc.project().findSetup(id);
    Physical out;
    const auto stock = doc.stockShape(id);
    REQUIRE(stock);
    out.stock = *stock;
    if (const auto pose = setupWorkholdingPose(doc, s)) {
        for (const PosedPart& part : pose->parts) {
            out.holding.push_back(s.wcs.toParent() * part.toWcs);
        }
    }
    if (s.placement) {
        const Setup placed = withPlacedWorkholding(doc, s);
        out.onMachine = projectOnMachine(placed, *placed.placement);
    }
    return out;
}

void checkSame(const Physical& a, const Physical& b) {
    REQUIRE(a.stock.kind == b.stock.kind);
    switch (a.stock.kind) {
    case StockShape::Kind::Box:
        CHECK(samePoints(a.stock.corners(), b.stock.corners()));
        break;
    case StockShape::Kind::Hex:
        CHECK(samePoints(a.stock.hexCorners(), b.stock.hexCorners()));
        break;
    default: {
        const std::vector<Vec3> ea{a.stock.base, a.stock.base + a.stock.axis * a.stock.length};
        const std::vector<Vec3> eb{b.stock.base, b.stock.base + b.stock.axis * b.stock.length};
        CHECK(samePoints(ea, eb));
        CHECK(std::abs(a.stock.diameter - b.stock.diameter) < 1e-6);
        break;
    }
    }
    REQUIRE(a.holding.size() == b.holding.size());
    for (std::size_t i = 0; i < a.holding.size(); ++i) {
        // Round stock is closed on as its mesh, a polygon whose corners depend on which end the
        // bar is built from: the jaws may close up to its deflection (0.01 mm) apart.
        const double tol = a.stock.kind == StockShape::Kind::Cylinder ? 0.011 : 1e-9;
        CHECK(a.holding[i].linear().isApprox(b.holding[i].linear(), 1e-9));
        CHECK((a.holding[i].translation() - b.holding[i].translation()).norm() < tol);
    }
    CHECK(a.onMachine.isApprox(b.onMachine, 1e-9));
}

AxisPick along(const Vec3& direction, bool flip = false) {
    return AxisPick{"test", std::nullopt, direction.normalized(), flip};
}

WcsOrientation picked(const Vec3& z, const Vec3& x, bool flipX = false) {
    WcsOrientation o;
    o.mode = OrientationMode::XZ;
    o.z = along(z);
    o.first = along(x, flipX);
    return o;
}

/// block_pocket (100 x 60 x 30) clamped in the test vise, its jaws closing along WCS Y.
struct InVise {
    Document doc = Document::open(kFixtures / "vise_project.ocam");
    Uuid id = doc.project().setups.front().id;

    const Setup& setup() const { return *doc.project().findSetup(id); }

    void change(const std::string& label, const std::function<void(Setup&)>& f) {
        ::ocam::test::edit(doc).modify(label, [&](Project& p) { f(*p.findSetup(id)); });
    }
    void orient(const WcsOrientation& o) {
        change("WCS", [&](Setup& s) { setOrientation(s, o); });
    }
    /// The jaws' closing direction (the vise template's Y, along which its jaws open), in the
    /// WCS and in the project.
    Vec3 jawsInWcs() const {
        return setupWorkholdingPose(doc, setup())->templateToWcs.linear() * Vec3::UnitY();
    }
    Vec3 jawsClose() const { return setup().wcs.toParent().linear() * jawsInWcs(); }
};

} // namespace

TEST_CASE("a WCS turned any way leaves the vise and the box stock where they are",
          "[document][wcs][wcs-change]") {
    InVise f;
    REQUIRE(f.setup().workholding);
    REQUIRE(f.setup().stock.kind == StockKind::Box);
    const Physical start = physical(f.doc, f.id);
    const Vec3 jaws = f.jawsClose();
    REQUIRE(near(f.jawsInWcs().cwiseAbs(), Vec3::UnitY()));

    SECTION("a pick on the part turns X onto the jaws") {
        f.orient(picked(Vec3::UnitZ(), Vec3::UnitY()));
        checkSame(start, physical(f.doc, f.id));
        // The jaws now close along WCS X.
        CHECK(near(f.jawsInWcs().cwiseAbs(), Vec3::UnitX()));
        CHECK(near(f.jawsClose(), jaws));
        // Back to the part's own axes: where it was, values and all.
        f.orient(WcsOrientation{});
        checkSame(start, physical(f.doc, f.id));
        CHECK(f.setup().workholding->rotation == 90);
    }
    SECTION("a flip") {
        f.orient(picked(Vec3::UnitZ(), Vec3::UnitX()));
        f.orient(picked(Vec3::UnitZ(), Vec3::UnitX(), true));
        checkSame(start, physical(f.doc, f.id));
    }
    SECTION("Z down: the vise's up is now WCS -Z") {
        f.orient(picked(-Vec3::UnitZ(), Vec3::UnitX()));
        checkSame(start, physical(f.doc, f.id));
        CHECK(near(f.setup().workholding->up, -Vec3::UnitZ()));
        // The stock's top offset is now at its bottom.
        CHECK(f.setup().stock.offsetBottom == 1.0);
    }
    SECTION("Z from a side: stock sized from the part becomes fixed where it is") {
        f.orient(picked(Vec3::UnitX(), Vec3::UnitY()));
        checkSame(start, physical(f.doc, f.id));
        // The new Y is the old Z: the vise stands on it.
        CHECK(near(f.setup().workholding->up, Vec3::UnitY()));
        CHECK(f.setup().stock.size == StockSize::Fixed);
        // And back.
        f.orient(WcsOrientation{});
        checkSame(start, physical(f.doc, f.id));
    }
    SECTION("a change of mode keeps the picks' axes and the vise") {
        f.orient(picked(Vec3::UnitZ(), Vec3::UnitY()));
        WcsOrientation yz;
        yz.mode = OrientationMode::YZ;
        f.orient(yz);
        checkSame(start, physical(f.doc, f.id));
    }
    SECTION("typed axes") {
        f.change("typed", [](Setup& s) {
            s.wcs.xAxis = -Vec3::UnitY();
            s.wcs.zAxis = Vec3::UnitZ();
        });
        checkSame(start, physical(f.doc, f.id));
    }
    SECTION("fixed stock keeps its sides, along the axes they are now on") {
        f.change("fixed", [](Setup& s) {
            s.stock.size = StockSize::Fixed;
            s.stock.boxSize = Vec3(110, 70, 40);
            s.stock.position[0] = {StockSide::Min, 2.0};
            s.stock.position[1] = {StockSide::Centre, 3.0};
            s.stock.position[2] = {StockSide::Max, 4.0};
        });
        const Physical fixed = physical(f.doc, f.id);
        f.orient(picked(Vec3::UnitZ(), Vec3::UnitY()));
        checkSame(fixed, physical(f.doc, f.id));
        const Stock& s = f.setup().stock;
        CHECK(near(s.boxSize, Vec3(70, 110, 40)));
        // The new X is the old Y, the new Y the old -X: the side at old -X is at new +Y.
        CHECK(s.position[0].side == StockSide::Centre);
        CHECK(s.position[0].offset == 3.0);
        CHECK(s.position[1].side == StockSide::Max);
        CHECK(s.position[1].offset == 2.0);
        CHECK(s.position[2].side == StockSide::Max);
    }
    SECTION("an origin moved elsewhere moves nothing") {
        f.change("origin", [](Setup& s) {
            WcsOrigin o;
            o.from = OriginFrom::PartBox;
            o.box = {0, 0, 0};
            o.offset = Vec3(3, 4, 5);
            s.originFrom = o;
        });
        checkSame(start, physical(f.doc, f.id));
    }
}

TEST_CASE("the setup page's WCS change, through the commands, keeps the vise and the placement",
          "[document][wcs][wcs-change][commands]") {
    InVise f;
    f.change("placed", [](Setup& s) {
        SetupPlacement p;
        p.target = Vec3(100, 50, 0);
        s.placement = p;
    });
    const Physical start = physical(f.doc, f.id);
    // As the page commits a pick (ADR-0010): the commands make exactly the change, with what the
    // document keeps itself.
    auto page = [&](const WcsOrientation& o) {
        commands::applyChange(f.doc, "Pick WCS axis",
                              [&](Project& p) { setOrientation(*p.findSetup(f.id), o); });
    };
    page(picked(-Vec3::UnitZ(), Vec3::UnitY()));
    checkSame(start, physical(f.doc, f.id));
    CHECK(near(f.jawsInWcs().cwiseAbs(), Vec3::UnitX()));
    CHECK(f.setup().placement->mountPoint == MountPoint::Picked);
    page(WcsOrientation{});
    checkSame(start, physical(f.doc, f.id));
    // One the document refuses says why, and changes nothing.
    const Project before = f.doc.project();
    CHECK_THROWS_WITH(page(picked(Vec3(0.0, std::sin(0.5), std::cos(0.5)), Vec3::UnitX())),
                      ContainsSubstring("not square"));
    CHECK(f.doc.project() == before);
}

TEST_CASE("a WCS not square to the current one is refused while it would move the vise",
          "[document][wcs][wcs-change]") {
    InVise f;
    const Project before = f.doc.project();
    const Vec3 tilted = Vec3(0.0, std::sin(0.5), std::cos(0.5));
    CHECK_THROWS_WITH(f.orient(picked(tilted, Vec3::UnitX())),
                      ContainsSubstring("not square") && ContainsSubstring("workholding"));
    CHECK(f.doc.project() == before);

    // Without the vise, fixed stock is refused as well; stock sized from the part follows.
    f.change("no vise", [](Setup& s) { s.workholding.reset(); });
    f.change("fixed", [](Setup& s) {
        s.stock.size = StockSize::Fixed;
        s.stock.boxSize = Vec3(110, 70, 40);
    });
    CHECK_THROWS_WITH(f.orient(picked(tilted, Vec3::UnitX())), ContainsSubstring("fixed stock"));
    f.change("sized", [](Setup& s) { s.stock.size = StockSize::OffsetFromPart; });
    f.orient(picked(tilted, Vec3::UnitX()));
    CHECK(near(f.setup().wcs.normalized().zAxis, tilted));
}

TEST_CASE("cylinder and hex stock keep their axis and flats through a WCS turn",
          "[document][wcs][wcs-change]") {
    InVise f;
    const StockKind kind = GENERATE(StockKind::Cylinder, StockKind::Hex);
    const StockSize size = GENERATE(StockSize::OffsetFromPart, StockSize::Fixed);
    CAPTURE(kind, size);
    f.change("bar", [&](Setup& s) {
        s.stock.kind = kind;
        s.stock.size = size;
        s.stock.axis = 0; // along the block's length
        s.stock.flats = 2;
        s.stock.diameter = 80.0;
        s.stock.length = 110.0;
        s.stock.position[0] = {StockSide::Min, 4.0};
        s.stock.offsetTop = 3.0;
        s.stock.offsetBottom = 1.0;
    });
    const Physical start = physical(f.doc, f.id);
    // X along -Y, then Z along the bar, then back.
    f.orient(picked(Vec3::UnitZ(), -Vec3::UnitY()));
    checkSame(start, physical(f.doc, f.id));
    CHECK(f.setup().stock.axis == 1);
    if (kind == StockKind::Hex) {
        CHECK(f.setup().stock.flats == 2);
    }
    f.orient(picked(-Vec3::UnitX(), Vec3::UnitY()));
    checkSame(start, physical(f.doc, f.id));
    CHECK(f.setup().stock.axis == 2);
    f.orient(WcsOrientation{});
    checkSame(start, physical(f.doc, f.id));
    CHECK(f.setup().stock.axis == 0);
}

TEST_CASE("a vise on a 4th axis (up along X) stays where it is through a WCS turn",
          "[document][wcs][wcs-change]") {
    InVise f;
    f.change("4th axis", [](Setup& s) {
        s.workholding->up = Vec3::UnitX();
        s.workholding->rotation = 0;
    });
    const Physical start = physical(f.doc, f.id);
    f.orient(picked(Vec3::UnitZ(), Vec3::UnitY()));
    checkSame(start, physical(f.doc, f.id));
    CHECK(near(f.setup().workholding->up, -Vec3::UnitY()));
    f.orient(picked(Vec3::UnitX(), -Vec3::UnitZ()));
    checkSame(start, physical(f.doc, f.id));
    CHECK(near(f.setup().workholding->up, Vec3::UnitZ()));
}

TEST_CASE("the placement on the machine stays where it is through a WCS change",
          "[document][wcs][wcs-change][placement]") {
    InVise f;
    const MountPoint mount =
        GENERATE(MountPoint::WcsOrigin, MountPoint::StockBox, MountPoint::WorkholdingDatum);
    CAPTURE(static_cast<int>(mount));
    f.change("placed", [&](Setup& s) {
        SetupPlacement p;
        p.target = Vec3(100, 50, 0);
        p.mountPoint = mount;
        p.mountBox = {0, 1, 0};
        p.rotation = Vec3(0, 0, 90);
        s.placement = p;
    });
    const Physical start = physical(f.doc, f.id);
    f.orient(picked(-Vec3::UnitZ(), Vec3::UnitY()));
    checkSame(start, physical(f.doc, f.id));
    f.change("origin", [](Setup& s) {
        WcsOrigin o = s.originFrom.value_or(WcsOrigin{});
        o.offset = Vec3(1, 2, 3);
        s.originFrom = o;
    });
    checkSame(start, physical(f.doc, f.id));
    // A later change of the stock still carries the work with its mount point.
    f.change("wider", [](Setup& s) { s.stock.offsetSide += 2.0; });
    CHECK(f.setup().placement->mountPoint ==
          (mount == MountPoint::WcsOrigin ? MountPoint::Picked : mount));
}

TEST_CASE("a vise kept from the source setup stays where it closed through WCS turns",
          "[document][wcs][wcs-change][keep-workholding]") {
    InVise f;
    const Uuid second = ::ocam::test::edit(f.doc).addSetup(f.setup().modelId);
    ::ocam::test::edit(f.doc).modify("linked", [&](Project& p) {
        Setup& s = *p.findSetup(second);
        s.stock = Stock{};
        s.stock.kind = StockKind::FromSetup;
        s.stock.sourceSetup = f.id;
        s.stock.workholdingFromSource = true;
    });
    const Physical first = physical(f.doc, f.id);
    const Physical linked = physical(f.doc, second);
    // The source's WCS turns: both stay.
    f.orient(picked(Vec3::UnitZ(), Vec3::UnitY()));
    checkSame(first, physical(f.doc, f.id));
    checkSame(linked, physical(f.doc, second));
    CHECK(f.doc.project().findSetup(second)->workholding == f.setup().workholding);
    // The linked setup's own WCS turns: it stays, its copy is still the source's.
    ::ocam::test::edit(f.doc).modify("linked WCS", [&](Project& p) {
        setOrientation(*p.findSetup(second), picked(Vec3::UnitX(), Vec3::UnitZ()));
    });
    checkSame(linked, physical(f.doc, second));
    CHECK(f.doc.project().findSetup(second)->workholding == f.setup().workholding);
}

TEST_CASE("a project of an earlier version opens unchanged", "[document][wcs][wcs-change]") {
    const Json file = toJson(Document::open(kFixtures / "vise_project.ocam").project());
    CHECK(toJson(projectFromJson(file)) == file);
}
