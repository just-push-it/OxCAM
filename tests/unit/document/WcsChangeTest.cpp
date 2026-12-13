// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A change of a setup's WCS moves nothing physical (issue #70, DL-0103): the stock, the
// workholding and the placement on the machine stay where they are, and the values that place
// them, along the stock axes, stay as they were.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Stock.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;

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
        CHECK(a.holding[i].isApprox(b.holding[i], 1e-9));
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

/// block_pocket (100 x 60 x 30) clamped in the test vise.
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
};

/// Z tilted at no square angle: the origin's box point is named along other axes, so it moves.
WcsOrientation tilted() {
    return picked(Vec3(0.0, std::sin(0.5), std::cos(0.5)), Vec3::UnitX());
}

/// The WCS turns that every test runs: a pick on the part, a flip, Z down, Z from a side, a tilt
/// at no square angle, a change of mode, and back to the stock's axes.
const std::vector<WcsOrientation>& turns() {
    static const std::vector<WcsOrientation> all = [] {
        WcsOrientation yz;
        yz.mode = OrientationMode::YZ;
        yz.z = along(Vec3::UnitZ());
        yz.first = along(Vec3::UnitX());
        return std::vector<WcsOrientation>{
            picked(Vec3::UnitZ(), Vec3::UnitY()),
            picked(Vec3::UnitZ(), Vec3::UnitY(), true),
            picked(-Vec3::UnitZ(), Vec3::UnitX()),
            picked(Vec3::UnitX(), Vec3::UnitY()),
            tilted(),
            yz,
            WcsOrientation{},
        };
    }();
    return all;
}

/// Each turn of turns() leaves the setup's work where it was, and the stock and workholding
/// values as they were.
void checkTurns(InVise& f) {
    const Physical start = physical(f.doc, f.id);
    const Stock stock = f.setup().stock;
    const std::optional<SetupWorkholding> holding = f.setup().workholding;
    for (const WcsOrientation& o : turns()) {
        f.orient(o);
        checkSame(start, physical(f.doc, f.id));
        CHECK(f.setup().stock == stock);
        CHECK(f.setup().workholding == holding);
    }
}

} // namespace

TEST_CASE("a WCS turned any way leaves the vise and the box stock where they are",
          "[document][wcs][wcs-change]") {
    InVise f;
    REQUIRE(f.setup().workholding);
    REQUIRE(f.setup().stock.kind == StockKind::Box);
    SECTION("stock sized from the part") {
        checkTurns(f);
    }
    SECTION("fixed stock with Min, Centre and Max sides") {
        f.change("fixed", [](Setup& s) {
            s.stock.size = StockSize::Fixed;
            s.stock.boxSize = Vec3(110, 70, 40);
            s.stock.position[0] = {StockSide::Min, 2.0};
            s.stock.position[1] = {StockSide::Centre, 3.0};
            s.stock.position[2] = {StockSide::Max, 4.0};
        });
        checkTurns(f);
    }
    SECTION("typed axes") {
        const Physical start = physical(f.doc, f.id);
        f.change("typed", [](Setup& s) {
            s.wcs.xAxis = -Vec3::UnitY();
            s.wcs.zAxis = Vec3::UnitZ();
        });
        checkSame(start, physical(f.doc, f.id));
    }
    SECTION("an origin moved elsewhere moves nothing") {
        const Physical start = physical(f.doc, f.id);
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
    checkTurns(f);
}

TEST_CASE("a vise on a 4th axis (up along X) stays where it is through a WCS turn",
          "[document][wcs][wcs-change]") {
    InVise f;
    f.change("4th axis", [](Setup& s) {
        s.workholding->up = Vec3::UnitX();
        s.workholding->rotation = 0;
    });
    checkTurns(f);
    // Z along the 4th axis, as such a setup is often programmed.
    const Physical start = physical(f.doc, f.id);
    f.orient(picked(Vec3::UnitX(), -Vec3::UnitZ()));
    checkSame(start, physical(f.doc, f.id));
    CHECK(near(f.setup().workholding->up, Vec3::UnitX()));
}

TEST_CASE("a placement by the WCS origin stays on the machine through a WCS change",
          "[document][wcs][wcs-change][placement]") {
    InVise f;
    const MountPoint mount = GENERATE(MountPoint::WcsOrigin, MountPoint::Picked,
                                      MountPoint::StockBox, MountPoint::WorkholdingDatum);
    CAPTURE(static_cast<int>(mount));
    f.change("placed", [&](Setup& s) {
        SetupPlacement p;
        p.target = Vec3(100, 50, 0);
        p.mountPoint = mount; // Picked with no point: the WCS origin
        p.mountBox = {0, 1, 0};
        p.rotation = Vec3(0, 0, 90);
        s.placement = p;
    });
    const Physical start = physical(f.doc, f.id);
    const bool byOrigin = mount == MountPoint::WcsOrigin || mount == MountPoint::Picked;
    const Vec3 origin = f.setup().wcs.origin;

    SECTION("a turn that moves the origin") {
        f.orient(tilted());
        REQUIRE(!near(f.setup().wcs.origin, origin));
        checkSame(start, physical(f.doc, f.id));
        if (byOrigin) {
            // Placed by the point where the origin was.
            CHECK(f.setup().placement->mountPoint == MountPoint::Picked);
            CHECK(near(*f.setup().placement->workPoint, origin));
            CHECK(f.setup().placement->workPointOn == "where the WCS origin was");
        } else {
            CHECK(f.setup().placement->mountPoint == mount);
        }
        // Every other turn keeps it too.
        for (const WcsOrientation& o : turns()) {
            f.orient(o);
            checkSame(start, physical(f.doc, f.id));
        }
    }
    SECTION("a new Origin from") {
        f.change("origin", [](Setup& s) {
            WcsOrigin o;
            o.from = OriginFrom::StockBox;
            o.box = {0, 0, 2};
            o.offset = Vec3(1, 2, 3);
            s.originFrom = o;
        });
        checkSame(start, physical(f.doc, f.id));
    }
    SECTION("a typed origin") {
        f.change("origin", [](Setup& s) {
            s.originFrom.reset();
            s.wcs.origin += Vec3(5, 6, 7);
        });
        checkSame(start, physical(f.doc, f.id));
    }
    SECTION("an origin that follows the stock still carries the work") {
        f.change("wider", [](Setup& s) { s.stock.offsetSide += 2.0; });
        CHECK(f.setup().placement->mountPoint == mount);
        CHECK(!f.setup().placement->workPoint);
    }
}

TEST_CASE("the setup page's WCS change, through the commands, keeps the placement",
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
    page(tilted());
    checkSame(start, physical(f.doc, f.id));
    CHECK(f.setup().placement->mountPoint == MountPoint::Picked);
    page(WcsOrientation{});
    checkSame(start, physical(f.doc, f.id));
}

TEST_CASE("a part moved and the WCS set in one change, through the commands",
          "[document][wcs][wcs-change][commands]") {
    // The part box's centre as origin: moving the part moves the origin with it, and the WCS
    // turned about that point leaves it there. One change of both moves the work only with the
    // part, as the same edits one after the other do.
    auto placed = [](Setup& s) {
        WcsOrigin o;
        o.from = OriginFrom::PartBox;
        o.box = {1, 1, 1};
        s.originFrom = o;
        SetupPlacement p;
        p.target = Vec3(100, 50, 0);
        s.placement = p;
    };
    InVise f;     // the change in one go, through the commands
    InVise apart; // the same edits one after the other
    f.change("placed", placed);
    apart.change("placed", placed);
    auto moved = [](Project& p) {
        p.models.front().placement.origin += Vec3(10, 0, 0);
    };
    const WcsOrientation turned = picked(Vec3::UnitZ(), Vec3::UnitY());

    SECTION("a turn about the origin") {
        commands::applyChange(f.doc, "Move and turn", [&](Project& p) {
            moved(p);
            setOrientation(*p.findSetup(f.id), turned);
        });
        ::ocam::test::edit(apart.doc).modify("Move", moved);
        const Physical partMoved = physical(apart.doc, apart.id);
        apart.orient(turned);
        checkSame(partMoved, physical(apart.doc, apart.id));
        checkSame(partMoved, physical(f.doc, f.id));
        CHECK(f.setup().placement == apart.setup().placement);
        CHECK(f.setup().placement->mountPoint == MountPoint::WcsOrigin);
    }
    SECTION("a new Origin from") {
        auto stockBox = [](Setup& s) {
            WcsOrigin o;
            o.from = OriginFrom::StockBox;
            o.box = {0, 0, 2};
            s.originFrom = o;
        };
        commands::applyChange(f.doc, "Move and set the origin", [&](Project& p) {
            moved(p);
            stockBox(*p.findSetup(f.id));
        });
        ::ocam::test::edit(apart.doc).modify("Move", moved);
        const Physical partMoved = physical(apart.doc, apart.id);
        const Vec3 centre = apart.setup().wcs.origin;
        apart.change("origin", stockBox);
        checkSame(partMoved, physical(apart.doc, apart.id));
        checkSame(partMoved, physical(f.doc, f.id));
        // Placed by the moved part's centre, where the origin was once the part had moved.
        REQUIRE(f.setup().placement->workPoint);
        CHECK(near(*f.setup().placement->workPoint, centre));
        CHECK(f.setup().placement == apart.setup().placement);
    }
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
