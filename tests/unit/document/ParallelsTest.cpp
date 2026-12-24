// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Parallels in a vise (DL-0144, #557): the vise's bed, increment, thicknesses and length, and a
// setup's choice of them, which gives its grip depth.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/SetupSheet.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <optional>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);
constexpr double kEighth = 3.175;
constexpr double kBedDepth = fixtures::vise::kJawTop - fixtures::vise::kBaseTop; // 30 mm

/// The test vise, taking parallels every 1/8 in, 1/8, 1/4 and 1/2 in thick and 6 in long.
WorkholdingPackage viseWithParallels() {
    WorkholdingPackage pkg = loadWorkholdingFile(kFixtures / "vise.ocamhold");
    WorkholdingDatum bed;
    bed.name = "Bed";
    bed.kind = DatumKind::Typed;
    bed.shape = DatumShape::Plane;
    bed.point = Vec3(0, 45, fixtures::vise::kBaseTop);
    bed.direction = Vec3::UnitZ();
    pkg.workholding.datums.push_back(bed);
    pkg.workholding.holdings.front().bed = "Bed";
    pkg.workholding.parallels = {kEighth, {kEighth, 2 * kEighth, 4 * kEighth}, 152.4};
    return pkg;
}

/// A plate with through holes near its edges, held across its width.
struct Held {
    Document doc;
    Uuid model;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;

    explicit Held(const WorkholdingPackage& vise, const char* part = "hole_segments.step") {
        model = ::ocam::test::edit(doc).importModel(kFixtures / part, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(model);
        doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setupId);
        ::ocam::test::edit(doc).modify(
            "turn", [&](Project& p) { p.findSetup(setupId)->workholding->rotation = 90; });
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }
    const SetupWorkholding& held() const { return *setup().workholding; }
    Json args(Json fields) const {
        return Json{{"setup", setupId.toString()}, {"fields", std::move(fields)}};
    }
    void set(Json fields) { (void)cmd::run(doc, "setup.workholding", args(std::move(fields))); }
    cmd::CommandError refused(Json fields) {
        const Project before = doc.project();
        try {
            set(std::move(fields));
        } catch (const cmd::CommandError& e) {
            CHECK(doc.project() == before);
            return e;
        }
        FAIL("expected setup.workholding to be refused");
        return cmd::CommandError(ErrorCode::Internal, "", "", "");
    }
    void update(const std::function<void(WorkholdingTemplate&)>& change) {
        ::ocam::test::edit(doc).modify("vise", [&](Project& p) { change(p.workholdings.front()); });
    }
    std::vector<PosedPart> parallels() const {
        std::vector<PosedPart> out;
        const std::optional<WorkholdingPose> pose = setupWorkholdingPose(doc, setup());
        REQUIRE(pose);
        for (const PosedPart& p : pose->parts) {
            if (p.box) {
                out.push_back(p);
            }
        }
        return out;
    }
    geom3d::Aabb3 stock() const {
        const auto mesh = stockMeshInWcs(doc, setup());
        REQUIRE(mesh);
        return mesh->bounds();
    }
    geom3d::Aabb3 body(const std::string& name) const {
        for (const auto& b : fixtureBodiesInWcs(doc, setup())) {
            if (b.name == name) {
                return b.mesh.bounds();
            }
        }
        FAIL("no body " << name);
        return {};
    }
};

} // namespace

TEST_CASE("a vise's parallels: JSON and validation", "[document][workholding][parallels]") {
    const WorkholdingTemplate plain = loadWorkholdingFile(kFixtures / "vise.ocamhold").workholding;
    CHECK_FALSE(toJson(plain).contains("parallels"));
    CHECK_FALSE(toJson(plain).at("holdings").at(0).contains("bed"));
    const WorkholdingTemplate w = viseWithParallels().workholding;
    CHECK(w.validate().empty());
    CHECK(workholdingFromJson(toJson(w), "vise") == w);
    CHECK_THAT(bedDepth(w, w.holdings.front()), WithinAbs(kBedDepth, 1e-9));
    const std::vector<double> heights = parallelHeights(w, w.holdings.front());
    REQUIRE(heights.size() == 9); // 28.575 is the last below the jaw tops
    CHECK_THAT(heights.back(), WithinAbs(9 * kEighth, 1e-9));

    const auto problem = [&](const std::function<void(WorkholdingTemplate&)>& change) {
        WorkholdingTemplate t = w;
        change(t);
        const auto issues = t.validate();
        return issues.empty() ? std::string() : issues.front();
    };
    CHECK_THAT(problem([](auto& t) { t.holdings.front().bed.clear(); }), ContainsSubstring("bed"));
    CHECK_THAT(problem([](auto& t) { t.parallels.thicknesses.clear(); }),
               ContainsSubstring("thickness"));
    CHECK_THAT(problem([](auto& t) { t.parallels.length = 0.0; }), ContainsSubstring("length"));
    CHECK_THAT(problem([](auto& t) { t.datums.back().point.z() = 80.0; }),
               ContainsSubstring("below the jaw tops"));
    CHECK_THAT(problem([](auto& t) { t.parallels.increment = 1e-9; }),
               ContainsSubstring("increment is too small"));
    // A bed that a member lifts against the jaw tops leaves no one grip depth.
    REQUIRE_FALSE(w.members.empty());
    CHECK(problem([](auto& t) { t.datums.back().member = t.members.front().name; }).empty());
    CHECK_THAT(problem([](auto& t) {
                   t.datums.back().member = t.members.front().name;
                   t.members.front().direction = Vec3(0, 1, 0.1);
               }),
               ContainsSubstring("same height apart") && ContainsSubstring(w.members.front().name));
    CHECK_THAT(problem([](auto& t) { t.holdings.front().bed = "Nothing"; }),
               ContainsSubstring("no datum 'Nothing'"));
    // Off: nothing is needed, and a holding with a bed goes on as it was.
    CHECK(problem([](auto& t) { t.parallels = {}; }).empty());

    // One a whole number of increments deep: parallels up to the jaw tops hold nothing.
    WorkholdingTemplate level = w;
    level.parallels.increment = 10.0;
    CHECK(parallelHeights(level, level.holdings.front()) == std::vector<double>{10.0, 20.0});
}

TEST_CASE("a setup's parallels stand against the jaws and give the grip depth",
          "[document][workholding][parallels]") {
    Held f(viseWithParallels());
    // A setup that takes such a vise starts with the stock on the bed.
    CHECK(f.held().parallelHeight == 0.0);
    REQUIRE(f.held().gripDepth);
    CHECK_THAT(*f.held().gripDepth, WithinAbs(kBedDepth, 1e-9));
    CHECK(f.parallels().empty());
    const double stockBottom = f.stock().min.z();
    CHECK_THAT(f.body("Fixed jaw").max.z(), WithinAbs(stockBottom + kBedDepth, 1e-6));
    CHECK_THAT(f.body("Base").max.z(), WithinAbs(stockBottom, 1e-6));

    f.set(Json{{"parallel_height", 25.4}, {"parallel_thickness", 6.35}});
    CHECK_THAT(*f.held().gripDepth, WithinAbs(kBedDepth - 25.4, 1e-9));
    CHECK_THAT(f.body("Fixed jaw").max.z(), WithinAbs(stockBottom + kBedDepth - 25.4, 1e-6));
    REQUIRE(f.parallels().size() == 2);
    // The jaws close along the WCS Y: each parallel's outer side on a jaw face.
    const geom3d::Aabb3 one = f.body("Parallel 1");
    const geom3d::Aabb3 two = f.body("Parallel 2");
    CHECK_THAT(one.max.z(), WithinAbs(stockBottom, 1e-6));
    CHECK_THAT(one.min.z(), WithinAbs(f.body("Base").max.z(), 1e-6));
    CHECK_THAT(one.min.y(), WithinAbs(f.body("Fixed jaw").max.y(), 1e-6));
    CHECK_THAT(two.max.y(), WithinAbs(f.body("Moving jaw").min.y(), 1e-6));
    for (const geom3d::Aabb3& b : {one, two}) {
        CHECK_THAT(b.size().x(), WithinAbs(152.4, 1e-6));
        CHECK_THAT(b.size().y(), WithinAbs(6.35, 1e-6));
        CHECK_THAT(b.size().z(), WithinAbs(25.4, 1e-6));
        CHECK_THAT(b.center().x(), WithinAbs(f.body("Fixed jaw").center().x(), 1e-6));
    }
    // They stay with the vise when the stock is shifted along the jaws.
    f.set(Json{{"shift", 12.0}});
    CHECK_THAT(f.body("Parallel 1").center().x(),
               WithinAbs(f.body("Fixed jaw").center().x(), 1e-6));
    CHECK_THAT(f.body("Fixed jaw").center().x(), !WithinAbs(one.center().x(), 1.0));

    // Saved and read back.
    const Json saved = toJson(f.doc.project());
    CHECK(saved.at("version") == kProjectVersion);
    const Json& placed = saved.at("setups").at(0).at("workholding");
    CHECK(placed.at("parallel_height") == 25.4);
    CHECK(placed.at("parallel_thickness") == 6.35);
    CHECK(projectFromJson(saved, "test").setups.front().workholding == f.setup().workholding);

    // The setup sheet's data and the printed sheet's.
    const Json sheet =
        setupSheetData(f.doc, {.time = "2026-01-02T03:04:05Z"}, f.cancel, f.progress);
    const Json& on = sheet.at("setups").at(0).at("workholding");
    CHECK_THAT(on.at("parallel_height").get<double>(), WithinAbs(25.4, 1e-3));
    CHECK_THAT(on.at("parallel_thickness").get<double>(), WithinAbs(6.35, 1e-3));
    CHECK_THAT(on.at("grip_depth").get<double>(), WithinAbs(kBedDepth - 25.4, 1e-3));

    // Two of this thickness between jaws closer than both.
    f.set(Json{{"parallel_thickness", 12.7}, {"jaws", "opening"}, {"opening", 20.0}});
    CHECK_THROWS_WITH(setupWorkholdingPose(f.doc, f.setup()),
                      ContainsSubstring("two parallels") && ContainsSubstring("do not fit"));
    CHECK(shownWorkholdingPose(f.doc, f.setup()));
}

TEST_CASE("parallels move the work in the vise, not its stock or its zero",
          "[document][workholding][parallels][stock]") {
    // Saved before the stock was stored: the angled plate with the larger stock of its time, and
    // what it is worked out as after an edit of a stock setting (DL-0143).
    Document doc = Document::open(std::filesystem::path(OCAM_SOURCE_DIR) /
                                  "tests/fixtures/project-v11/turned_stock.ocam");
    const Uuid id = doc.project().setups.front().id;
    const auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(id);
    };
    CancelToken cancel;
    NullProgress progress;
    const WorkholdingPackage vise = viseWithParallels();
    doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), id);
    ::ocam::test::edit(doc).modify("placement", [&](Project& p) {
        Setup& s = *p.findSetup(id);
        s.workholding->rotation = 90;
        SetupPlacement on;
        on.target = Vec3(10, 20, 30);
        on.mountPoint = MountPoint::WorkholdingDatum;
        s.placement = on;
    });
    const auto parallel = [&](double height) {
        (void)cmd::run(
            doc, "setup.workholding",
            Json{{"setup", id.toString()},
                 {"fields", {{"parallel_height", height}, {"parallel_thickness", 6.35}}}});
    };
    const auto zeroOnMachine = [&] {
        const machine::Machine* m = findMachineFor(doc.project(), setup());
        REQUIRE(m);
        return Vec3(workMount(withPlacedWorkholding(doc, setup()), *m).wcs.translation());
    };
    const auto check = [&](const Vec3& size) {
        const std::optional<WorkedOutStock> stock = setup().workedOut;
        const auto wcs = setup().wcs;
        REQUIRE(stock);
        CHECK((stock->shape->box.size() - size).norm() < 1e-3);
        parallel(0.0);
        const Vec3 onBed = zeroOnMachine();
        parallel(25.4);
        CHECK(setup().workedOut == stock);
        CHECK(setup().wcs == wcs);
        CHECK((zeroOnMachine() - onBed - Vec3(0, 0, 25.4)).norm() < 1e-6); // the vise stays
        // Placed by the bottom of the stock, that stays on the target and the vise goes down.
        const auto by = [&](MountPoint point) {
            ::ocam::test::edit(doc).modify(
                "mount", [&](Project& p) { p.findSetup(id)->placement->mountPoint = point; });
        };
        by(MountPoint::StockBox);
        const Vec3 bottom = zeroOnMachine();
        CHECK_THAT(bottom.z(), WithinAbs(30.0 + size.z(), 1e-6)); // the zero is on the stock's top
        parallel(12.7);
        CHECK((zeroOnMachine() - bottom).norm() < 1e-9);
        by(MountPoint::WorkholdingDatum);
        CHECK(setup().workedOut == stock);
        CHECK(setup().wcs == wcs);
        // Both are in the file, and it is as its schema says.
        const Json saved = toJson(doc.project());
        CHECK_NOTHROW(projectSchema().validate(saved, "saved"));
        CHECK(saved.at("setups").at(0).at("workholding").at("parallel_height") == 12.7);
        CHECK(saved.at("setups").at(0).contains("worked_out_stock"));
        CHECK(projectFromJson(saved, "saved").setups == doc.project().setups);
    };
    check(Vec3(110, 100, 15));
    ::ocam::test::edit(doc).modify("stock",
                                   [&](Project& p) { p.findSetup(id)->stock.offsetSide = 4.0; });
    CHECK(setup().workholding->parallelHeight == 12.7);
    check(Vec3(100, 35, 15));
}

TEST_CASE("a self-centring vise's parallels follow both jaws",
          "[document][workholding][parallels]") {
    WorkholdingPackage vise = loadWorkholdingFile(kFixtures / "selfcentring.ocamhold");
    WorkholdingDatum bed;
    bed.name = "Bed";
    bed.kind = DatumKind::Typed;
    bed.shape = DatumShape::Plane;
    bed.point = Vec3(0, 0, fixtures::selfcentring::kBaseTop);
    bed.direction = Vec3::UnitZ();
    vise.workholding.datums.push_back(bed);
    vise.workholding.holdings.front().bed = "Bed";
    vise.workholding.parallels = {5.0, {8.0}, 100.0};
    Held f(vise);
    f.set(Json{{"parallel_height", 20.0}}); // the one thickness there is
    CHECK(f.held().parallelThickness == 8.0);
    const geom3d::Aabb3 one = f.body("Parallel 1");
    const geom3d::Aabb3 two = f.body("Parallel 2");
    const geom3d::Aabb3 stock = f.stock();
    CHECK_THAT(one.min.y(), WithinAbs(stock.min.y(), 1e-6));
    CHECK_THAT(two.max.y(), WithinAbs(stock.max.y(), 1e-6));
    CHECK_THAT(one.max.z(), WithinAbs(stock.min.z(), 1e-6));
}

TEST_CASE("setup.workholding refuses parallels the vise does not have",
          "[document][workholding][parallels][commands]") {
    Held f(viseWithParallels());
    const cmd::CommandError between =
        f.refused(Json{{"parallel_height", 10.0}, {"parallel_thickness", 6.35}});
    CHECK(between.path() == "/fields/parallel_height");
    CHECK_THAT(between.what(), ContainsSubstring("9.525 mm") && ContainsSubstring("12.700 mm"));
    CHECK_THAT(f.refused(Json{{"parallel_height", 31.75}, {"parallel_thickness", 6.35}}).what(),
               ContainsSubstring("too tall") && ContainsSubstring("28.575 mm"));
    CHECK_THAT(f.refused(Json{{"parallel_height", 1.0}, {"parallel_thickness", 6.35}}).what(),
               ContainsSubstring("3.175 mm"));
    const cmd::CommandError thickness =
        f.refused(Json{{"parallel_height", 12.7}, {"parallel_thickness", 5.0}});
    CHECK(thickness.path() == "/fields/parallel_thickness");
    CHECK_THAT(thickness.what(), ContainsSubstring("3.175 mm, 6.350 mm, 12.700 mm"));
    // Several to choose from: it asks.
    CHECK(f.refused(Json{{"parallel_height", 12.7}}).path() == "/fields/parallel_thickness");
    // Next to none is not none.
    CHECK(f.refused(Json{{"parallel_height", 0.0005}}).path() == "/fields/parallel_height");
    // Rounded to a thousandth is the parallel itself.
    f.set(Json{{"parallel_height", 9.5245}, {"parallel_thickness", 3.1755}});
    CHECK(f.held().parallelHeight == 3 * kEighth);
    CHECK(f.held().parallelThickness == kEighth);
    // The grip depth is theirs, typed or by a formula.
    const cmd::CommandError grip = f.refused(Json{{"grip_depth", 8.0}});
    CHECK(grip.path() == "/fields/grip_depth");
    CHECK_THAT(grip.what(), ContainsSubstring("parallel_height"));
    CHECK_THROWS_AS(cmd::run(f.doc, "setup.set",
                             Json{{"setup", f.setupId.toString()},
                                  {"formulas", {{"workholding_grip_depth", "4 * 2"}}}}),
                    cmd::CommandError);
    // Back to none keeps the bed under the stock.
    f.set(Json{{"parallel_height", 0}});
    CHECK_THAT(*f.held().gripDepth, WithinAbs(kBedDepth, 1e-9));

    // A vise that takes none refuses them, and its grip depth is typed.
    Held plain(loadWorkholdingFile(kFixtures / "vise.ocamhold"));
    CHECK_FALSE(plain.held().parallelHeight);
    CHECK_THAT(plain.refused(Json{{"parallel_height", 12.7}}).what(),
               ContainsSubstring("takes no parallels"));
    plain.set(Json{{"grip_depth", 8.0}});
    CHECK(plain.held().gripDepth == 8.0);
}

TEST_CASE("a vise that starts to take parallels leaves its setups as they are",
          "[document][workholding][parallels]") {
    Held f(loadWorkholdingFile(kFixtures / "vise.ocamhold"));
    (void)cmd::run(f.doc, "setup.set",
                   Json{{"setup", f.setupId.toString()},
                        {"fields", {{"workholding", {{"grip_depth", 8.0}}}}},
                        {"formulas", {{"workholding_grip_depth", "2 * 4.5"}}}});
    REQUIRE_THAT(*f.held().gripDepth, WithinAbs(9.0, 1e-9));
    const SetupWorkholding before = f.held();
    const WorkholdingPose pose = *setupWorkholdingPose(f.doc, f.setup());
    WorkholdingPackage vise = viseWithParallels();
    f.doc.updateWorkholding(vise, importWorkholdingBodies(vise, f.cancel, f.progress));
    CHECK(f.held() == before);
    CHECK(f.setup().formulas.contains("workholding_grip_depth"));
    const WorkholdingPose after = *setupWorkholdingPose(f.doc, f.setup());
    CHECK(after.templateToWcs.isApprox(pose.templateToWcs));
    CHECK(after.parts.size() == pose.parts.size());
    // Its grip depth is not typed any more; other fields change as before.
    CHECK(f.refused(Json{{"grip_depth", 7.0}}).path() == "/fields/grip_depth");
    f.set(Json{{"shift", 3.0}});
    CHECK_FALSE(f.held().parallelHeight);
    CHECK_THAT(*f.held().gripDepth, WithinAbs(9.0, 1e-9));

    // Choosing goes over to them, and the formula goes.
    f.set(Json{{"parallel_height", 25.4}, {"parallel_thickness", kEighth}});
    CHECK_THAT(*f.held().gripDepth, WithinAbs(kBedDepth - 25.4, 1e-9));
    CHECK_FALSE(f.setup().formulas.contains("workholding_grip_depth"));

    const double grip = *f.held().gripDepth;
    const auto refusal = [&] {
        CHECK(*f.held().gripDepth == grip); // nothing moves
        try {
            (void)setupWorkholdingPose(f.doc, f.setup());
        } catch (const Error& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    CHECK(refusal().empty());
    SECTION("another increment") {
        f.update([](WorkholdingTemplate& w) { w.parallels.increment = 10.0; });
        CHECK_THAT(refusal(), ContainsSubstring("25.400 mm") && ContainsSubstring("20.000 mm"));
        const Json shown =
            cmd::run(f.doc, "project.get", Json::object()).at("setups").at(0).at("workholding");
        CHECK_THAT(shown.at("problem").get<std::string>(), ContainsSubstring("25.400 mm"));
        CHECK(shown.at("parallel_height") == 25.4);
        CHECK(shown.at("parallel_thickness") == kEighth);
        CHECK(f.held().parallelHeight == 25.4);
        f.set(Json{{"shift", 1.0}}); // other fields still change
        f.set(Json{{"parallel_height", 20.0}});
        CHECK_THAT(*f.held().gripDepth, WithinAbs(10.0, 1e-9));
    }
    SECTION("a thickness taken off") {
        f.update([](WorkholdingTemplate& w) { w.parallels.thicknesses = {6.35, 12.7}; });
        CHECK_THAT(refusal(),
                   ContainsSubstring("3.175 mm thick") && ContainsSubstring("6.350 mm, 12.700 mm"));
        f.set(Json{{"parallel_height", 0.0}}); // without any, their thickness is no matter
        CHECK(setupWorkholdingPose(f.doc, f.setup()));
    }
    SECTION("no parallels any more") {
        f.update([](WorkholdingTemplate& w) { w.parallels = {}; });
        CHECK_THAT(refusal(), ContainsSubstring("takes no parallels"));
        f.set(Json{{"grip_depth", grip}}); // typed, even as it is
        CHECK_FALSE(f.held().parallelHeight);
        CHECK(refusal().empty());
    }
    SECTION("a seat now") {
        f.update([](WorkholdingTemplate& w) {
            w.parallels = {};
            w.holdings.front().kind = HoldingKind::Seat;
        });
        CHECK_THAT(refusal(), ContainsSubstring("takes no parallels"));
        const Json sheet =
            setupSheetData(f.doc, {.time = "2026-01-02T03:04:05Z"}, f.cancel, f.progress);
        CHECK(sheet.at("setups").at(0).at("workholding").at("parallel_height").is_null());
        f.set(Json{{"parallel_height", 0}});
        CHECK_FALSE(f.held().parallelHeight);
        CHECK(refusal().empty());
    }
    SECTION("no bed any more") {
        f.update([](WorkholdingTemplate& w) {
            w.parallels = {};
            w.holdings.front().bed.clear();
        });
        CHECK_THAT(refusal(), ContainsSubstring("takes no parallels"));
        f.set(Json{{"grip_depth", 6.0}});
        CHECK(setupWorkholdingPose(f.doc, f.setup()));
        CHECK(f.held().gripDepth == 6.0);
    }
}

TEST_CASE("a hole near a jaw is checked against the parallel under it",
          "[document][workholding][parallels][generate]") {
    using namespace fixtures;
    Held f(viseWithParallels());
    const tooling::Tool drill = testing::withPreset(
        tooling::makeDrill(1, hole_segments::kPlainHole, 118.0 * kPi / 180.0, 60.0, 100.0));
    const cad::Model& plate = *f.doc.model(f.model);
    Operation op;
    op.name = "Drill";
    op.type = "drill";
    op.toolId = drill.id;
    op.presetId = drill.presets.front().id;
    op.parameters = Json{
        {"depth_mode", "full_diameter"}, {"breakthrough", 2.0}, {"collision_detection", "fail"}};
    op.heights = defaultHeights(op);
    for (int i = 1; i <= cad::subShapeCount(plate, cad::SubShapeType::Face); ++i) {
        const auto g = cad::subShapeGeometry(plate, cad::SubShapeType::Face, i);
        if (g.kind == cad::SubShapeGeometry::Kind::Cylinder &&
            std::hypot(g.point.x() - hole_segments::kPlainX, g.point.y() - hole_segments::kPlainY) <
                1e-6) {
            op.geometry = {{f.model, cad::SubShapeType::Face, i,
                            cad::signatureOf(plate, cad::SubShapeType::Face, i)}};
        }
    }
    REQUIRE(op.geometry.size() == 1);
    ::ocam::test::edit(f.doc).modify("drill", [&](Project& p) {
        p.tools.tools.push_back(drill);
        p.findSetup(f.setupId)->operations.push_back(op);
    });
    const auto generate = [&] {
        return generateToolpath(f.doc, f.setup(), f.setup().operations.front(), f.cancel,
                                f.progress);
    };
    // On the bed, and on parallels of either height: each its own keys.
    const auto keys = [&] {
        return std::pair{toolpathInputKey(f.doc, f.setup(), f.setup().operations.front()),
                         simulationInputKey(f.doc, f.setup())};
    };
    const auto onBed = keys();
    f.set(Json{{"parallel_height", 12.7}, {"parallel_thickness", kEighth}});
    const auto low = keys();
    CHECK(low.first != onBed.first);
    CHECK(low.second != onBed.second);
    // The hole is 7 to 15 mm from the jaw: thin parallels leave it clear, half an inch does not.
    f.set(Json{{"parallel_height", 25.4}, {"parallel_thickness", kEighth}});
    CHECK(keys().first != low.first);
    CHECK(keys().second != low.second);
    const std::string thin = toolpathInputKey(f.doc, f.setup(), f.setup().operations.front());
    CHECK_NOTHROW(generate());
    f.set(Json{{"parallel_thickness", 4 * kEighth}});
    CHECK(toolpathInputKey(f.doc, f.setup(), f.setup().operations.front()) != thin);
    CHECK_THROWS_WITH(generate(), ContainsSubstring("workholding"));
}
