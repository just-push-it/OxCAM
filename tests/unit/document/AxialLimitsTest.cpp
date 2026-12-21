// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Front and Back limits of rotary operations along the rotary axis (DL-0108): what they come to,
// toolpaths that keep within them at the tool's edge, the defaults and the project file.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <filesystem>
#include <functional>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;

namespace {

/// The 4th-axis fixture: a shaft along WCS X from 0 to 80, a ring groove from 8 to 16 and a
/// groove from 30 to 50; operation 0 pockets them with a 6 mm mill.
struct Rotary {
    CancelToken cancel;
    NullProgress progress;
    Document doc{Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "rotary_project.ocam")};

    const Setup& setup() const { return doc.project().setups.front(); }
    const Operation& op() const { return setup().operations.front(); }
    void set(const std::function<void(Operation&)>& change) {
        ::ocam::test::edit(doc).modify(
            "Limits", [&](Project& p) { change(p.setups.front().operations.front()); });
    }
    toolpath::Toolpath generate() { return generateToolpath(doc, setup(), op(), cancel, progress); }
    /// The cylindrical faces of radius `radius`.
    std::vector<ShapeRef> cylinder(double radius) const {
        const cad::Model& model = *doc.model(*setup().modelId);
        std::vector<ShapeRef> out;
        for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Face); ++i) {
            const cad::SubShapeGeometry g =
                cad::subShapeGeometry(model, cad::SubShapeType::Face, i);
            if (g.kind == cad::SubShapeGeometry::Kind::Cylinder &&
                std::abs(g.radius - radius) < 1e-6) {
                out.push_back({*setup().modelId, cad::SubShapeType::Face, i,
                               cad::signatureOf(model, cad::SubShapeType::Face, i)});
            }
        }
        REQUIRE_FALSE(out.empty());
        return out;
    }
};

constexpr double kR = 3.0; // the mill's radius

/// Every move keeps the tool's edge between `lo` and `hi` along X.
void edgeWithin(const toolpath::Toolpath& tp, double lo, double hi) {
    REQUIRE_FALSE(tp.moves.empty());
    for (const toolpath::Move& m : tp.moves) {
        CHECK(m.end.x() - kR >= lo - 0.01);
        CHECK(m.end.x() + kR <= hi + 0.01);
    }
}

/// The lowest and highest X of the tool's centre where it cuts below `radius`.
std::pair<double, double> cutSpan(const toolpath::Toolpath& tp, double radius) {
    double lo = 1e9, hi = -1e9;
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind != toolpath::MoveKind::Rapid && std::hypot(m.end.y(), m.end.z()) < radius) {
            lo = std::min(lo, m.end.x());
            hi = std::max(hi, m.end.x());
        }
    }
    return {lo, hi};
}

} // namespace

TEST_CASE("limits: the defaults are the part's ends, open", "[document][wrap][limits]") {
    using namespace fixtures::rotary;
    Rotary f;
    CHECK(f.op().limits.isDefault()); // a file without them
    const AxialLimitValues v = operationLimits(f.doc, f.setup(), f.op());
    CHECK(v.axis == Vec3::UnitX());
    CHECK(v.frontSign == 1); // no workholding: the Back at the lower X
    CHECK(v.back == Catch::Approx(0.0).margin(1e-6));
    CHECK(v.front == Catch::Approx(kLength).margin(1e-6));
    CHECK_FALSE(v.frontStops);
    CHECK_FALSE(v.backStops);

    // The same toolpath as the same ends given another way: the part's ends are where the
    // strategy has them, to the last bit.
    const toolpath::Toolpath plain = f.generate();
    f.set([&](Operation& o) {
        o.limits.front = {LimitRef::Origin, -v.front, std::nullopt, LimitEnd::Open};
        o.limits.back = {LimitRef::Origin, v.back, std::nullopt, LimitEnd::Open};
    });
    const toolpath::Toolpath same = f.generate();
    REQUIRE(plain.moves.size() == same.moves.size());
    for (std::size_t k = 0; k < plain.moves.size(); ++k) {
        CHECK(plain.moves[k].end == same.moves[k].end);
    }
}

TEST_CASE("limits: references and offsets", "[document][wrap][limits]") {
    using namespace fixtures::rotary;
    Rotary f;
    auto values = [&](LimitSetting front, LimitSetting back) {
        f.set([&](Operation& o) {
            o.limits.front = front;
            o.limits.back = back;
        });
        return operationLimits(f.doc, f.setup(), f.op());
    };
    using R = LimitRef;
    SECTION("offsets go into the range") {
        const AxialLimitValues v = values({R::PartFront, 5.0}, {R::PartBack, 7.0});
        CHECK(v.front == Catch::Approx(kLength - 5.0).margin(1e-6));
        CHECK(v.back == Catch::Approx(7.0).margin(1e-6));
        const AxialLimitValues out = values({R::PartFront, -2.0}, {R::PartBack, -3.0});
        CHECK(out.front == Catch::Approx(kLength + 2.0).margin(1e-6));
        CHECK(out.back == Catch::Approx(-3.0).margin(1e-6));
    }
    SECTION("the stock's ends, WCS zero and a picked face") {
        const ShapeRef ring = f.cylinder(kDiameter / 2.0 - kRingDepth).front();
        const AxialLimitValues v =
            values({R::Picked, 0.0, ring}, {R::Origin, -4.0}); // the ring groove's floor
        CHECK(v.front == Catch::Approx((kRingX0 + kRingX1) / 2.0).margin(1e-3));
        CHECK(v.back == Catch::Approx(-4.0).margin(1e-9));
        const AxialLimitValues s = values({R::StockFront, 0.0}, {R::StockBack, 1.0});
        CHECK(s.front == Catch::Approx(kLength).margin(1e-6)); // the bar is the part's length
        CHECK(s.back == Catch::Approx(1.0).margin(1e-6));
    }
    SECTION("refusals: no workholding, no pick, the Front behind the Back") {
        CHECK_THROWS_WITH(values({R::PartFront}, {R::Workholding}),
                          ContainsSubstring("no workholding"));
        CHECK_THROWS_WITH(values({R::Picked}, {R::PartBack}),
                          ContainsSubstring("pick a face or edge for the Front limit"));
        CHECK_THROWS_WITH(values({R::PartBack, -1.0}, {R::PartFront, -1.0}),
                          ContainsSubstring("not in front of the Back"));
    }
}

TEST_CASE("limits: a wrapped pocket within them, at the tool's edge", "[document][wrap][limits]") {
    using namespace fixtures::rotary;
    Rotary f;
    const double R = kDiameter / 2.0;
    SECTION("stops: the groove from 35 on, the ring groove not at all") {
        f.set([](Operation& o) {
            o.limits.back = {LimitRef::PartBack, 35.0, std::nullopt, LimitEnd::Stop};
            o.limits.front = {LimitRef::PartFront, 0.0, std::nullopt, LimitEnd::Stop};
        });
        const toolpath::Toolpath tp = f.generate();
        edgeWithin(tp, 35.0, kLength);
        const auto [lo, hi] = cutSpan(tp, R - 1e-3);
        CHECK(lo == Catch::Approx(35.0 + kR).margin(0.05));
        CHECK(hi == Catch::Approx(kGrooveX1 - kR).margin(0.05));
    }
    SECTION("a negative offset past the part's end still stops there") {
        f.set([](Operation& o) {
            o.limits.back = {LimitRef::PartBack, -1.0, std::nullopt, LimitEnd::Stop};
        });
        edgeWithin(f.generate(), -1.0, 1e9);
    }
}

TEST_CASE("limits: a wrapped contour within them, at the tool's edge", "[document][wrap][limits]") {
    using namespace fixtures::rotary;
    Rotary f;
    const double grooveFloor = kDiameter / 2.0 - kGrooveDepth;
    f.set([&](Operation& o) {
        o.type = "rotary_contour";
        o.geometry = f.cylinder(grooveFloor);
        o.parameters = Json::object();
        o.limits.front = {LimitRef::Origin, -40.0, std::nullopt, LimitEnd::Stop}; // at X 40
    });
    const toolpath::Toolpath tp = f.generate();
    edgeWithin(tp, -1e9, 40.0);
    const auto [lo, hi] = cutSpan(tp, grooveFloor + 1e-3);
    CHECK(lo == Catch::Approx(kGrooveX0 + kR).margin(0.02));
    CHECK(hi == Catch::Approx(40.0 - kR).margin(0.02));
}

TEST_CASE("limits: the project file", "[document][io][limits]") {
    Rotary f;
    const ShapeRef ring =
        f.cylinder(fixtures::rotary::kDiameter / 2.0 - fixtures::rotary::kRingDepth).front();
    f.set([&](Operation& o) {
        o.limits.front = {LimitRef::Picked, -1.5, ring, LimitEnd::Stop};
        o.limits.back = {LimitRef::StockBack, 2.25, std::nullopt, LimitEnd::Open};
    });
    const Json saved = toJson(f.doc.project());
    const Project back = projectFromJson(saved);
    CHECK(back.setups.front().operations.front().limits == f.op().limits);

    SECTION("files without them, or without one, get the part's ends, open") {
        Json old = saved;
        Json& op = old["setups"][0]["operations"][0];
        op.erase("limits");
        CHECK(projectFromJson(old).setups.front().operations.front().limits.isDefault());
        Json half = saved;
        half["setups"][0]["operations"][0]["limits"].erase("back");
        const OperationLimits l = projectFromJson(half).setups.front().operations.front().limits;
        CHECK(l.front == f.op().limits.front);
        CHECK(l.back == OperationLimits{}.back);
    }
    SECTION("default limits are not written") {
        f.set([](Operation& o) { o.limits = {}; });
        CHECK_FALSE(toJson(f.doc.project())["setups"][0]["operations"][0].contains("limits"));
    }
}

TEST_CASE("limits: a new operation's", "[document][limits]") {
    Setup s;
    const OperationLimits plain = newOperationLimits(s, "rotary_pocket");
    CHECK(plain.front == LimitSetting{LimitRef::PartFront});
    CHECK(plain.back == LimitSetting{LimitRef::StockBack, 0.0, std::nullopt, LimitEnd::Stop});
    s.workholding = SetupWorkholding{};
    s.fixtureClearance = 1.5;
    const OperationLimits held = newOperationLimits(s, "rotary_contour");
    CHECK(held.back == LimitSetting{LimitRef::Workholding, 1.5, std::nullopt, LimitEnd::Stop});
    CHECK(newOperationLimits(s, "pocket2d").isDefault()); // no limits there
}

TEST_CASE("limits: from a chuck on the 4th axis", "[document][wrap][workholding][limits]") {
    using namespace fixtures::rotary;
    Rotary f;
    const Uuid setupId = f.setup().id;
    const WorkholdingPackage chuck =
        loadWorkholdingFile(std::filesystem::path(OCAM_FIXTURE_DIR) / "chuck.ocamhold");
    f.doc.useWorkholding(chuck, importWorkholdingBodies(chuck, f.cancel, f.progress), setupId);
    auto change = [&](const std::function<void(Setup&)>& edit) {
        ::ocam::test::edit(f.doc).modify("Change it",
                                         [&](Project& p) { edit(*p.findSetup(setupId)); });
    };
    // Out of the faceplate along +X, gripping the bar's end: the jaws' front at X 15.
    change([](Setup& s) { s.workholding->up = Vec3::UnitX(); });
    f.set([](Operation& o) {
        o.limits.back = {LimitRef::Workholding, 1.0, std::nullopt, LimitEnd::Stop};
    });
    const AxialLimitValues v = operationLimits(f.doc, f.setup(), f.op());
    CHECK(v.frontSign == 1);
    CHECK(v.back == Catch::Approx(fixtures::chuck::kGripLength + 1.0).margin(0.1));
    const toolpath::Toolpath tp = f.generate();
    edgeWithin(tp, v.back, 1e9);
    CHECK_FALSE(tp.hasFixtureContact());

    // The WCS flipped along the bar (the setup page's Flip): nothing moves, but the WCS's X now
    // points from the part into the chuck. The workholding's up is along the stock's axes
    // (DL-0103), so the Front is now down the WCS's X, and the limits are where they were.
    const Frame wcs = f.setup().wcs.normalized();
    const Transform3 before = f.setup().wcs.toParent();
    WcsOrientation flipped;
    flipped.mode = OrientationMode::XZ;
    flipped.first = AxisPick{"the bar", std::nullopt, wcs.xAxis, true};
    flipped.z = AxisPick{"up", std::nullopt, wcs.zAxis, false};
    change([&](Setup& s) { setOrientation(s, flipped); });
    const Transform3 after = f.setup().wcs.toParent();
    const AxialLimitValues t = operationLimits(f.doc, f.setup(), f.op());
    CHECK(t.frontSign == -1);
    const auto inBefore = [&](double x) {
        return (before.inverse() * after * Vec3(x, 0, 0)).x();
    };
    CHECK(inBefore(t.back) == Catch::Approx(v.back).margin(1e-6));
    CHECK(inBefore(t.front) == Catch::Approx(v.front).margin(1e-6));
}

TEST_CASE("a wrapped pocket refuses a WCS off the bar's axis (#479)", "[document][wrap]") {
    Rotary f;
    for (const StockSize size : {StockSize::OffsetFromPart, StockSize::Part}) {
        ::ocam::test::edit(f.doc).modify("stock", [&](Project& p) {
            p.setups.front().stock.kind = StockKind::Cylinder;
            p.setups.front().stock.size = size;
        });
        INFO(static_cast<int>(size));
        // On the axis: it cuts.
        CHECK_FALSE(f.generate().moves.empty());
        // The WCS moved off the bar's axis (a new setup's origin at the stock's corner): the
        // bar would turn about another axis than the one the toolpath wraps round.
        ::ocam::test::edit(f.doc).modify(
            "wcs", [&](Project& p) { p.setups.front().wcs.origin += Vec3(0.0, 5.0, 5.0); });
        CHECK_THROWS_WITH(
            f.generate(),
            ContainsSubstring("the setup's WCS origin is off the cylinder stock's axis"));
        ::ocam::test::edit(f.doc).modify(
            "wcs", [&](Project& p) { p.setups.front().wcs.origin -= Vec3(0.0, 5.0, 5.0); });
    }
}
