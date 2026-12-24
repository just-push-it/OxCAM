// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "StepColours.hpp"
#include "TestProject.hpp"
#include "ViseTemplate.hpp"

#include <ocam/cad/Assembly.hpp>
#include <ocam/cad/Datum.hpp>
#include <ocam/cad/Features.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Revolve.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/FixtureHits.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/ResizedModel.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Sha256.hpp>
#include <ocam/geom3d/Bvh.hpp>
#include <ocam/tooling/Profile.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <numbers>
#include <set>
#include <tuple>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::Equals;
using Catch::Matchers::StartsWith;
using Catch::Matchers::WithinAbs;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);

bool near(const Vec3& a, const Vec3& b, double tol = 1e-6) {
    return (a - b).norm() < tol;
}

/// A version 1 vise document as OpenCAM wrote it: the jaws open along +Y, the fixed jaw's face
/// at Y 20, its top at Z 70, the moving jaw modelled 50 mm away, openings 0 to 150 mm.
Json v1Vise(const std::string& kind = "vise") {
    const bool centring = kind == "self_centring";
    Json bodies = Json::array();
    for (const auto& [name, role] :
         {std::pair{"base", "base"}, std::pair{"fixed", "fixed_jaw"}, std::pair{"moving", "jaw"}}) {
        const std::string r = centring && std::string(role) == "fixed_jaw" ? "opposite_jaw" : role;
        bodies.push_back({{"id", Uuid::generate().toString()},
                          {"name", name},
                          {"sha256", sha256Hex(name)},
                          {"role", r}});
    }
    return {{"format", "opencam.workholding"},
            {"version", 1},
            {"units", "mm"},
            {"id", Uuid::generate().toString()},
            {"name", "Vise"},
            {"description", ""},
            {"kind", kind},
            {"datum",
             {{"origin", Json::array({0, centring ? 45 : 20, 70})},
              {"x_axis", Json::array({0, 1, 0})},
              {"z_axis", Json::array({0, 0, 1})}}},
            {"modelled_opening", 50},
            {"min_opening", 0},
            {"max_opening", 150},
            {"bodies", bodies}};
}

const PosedPart& partOn(const WorkholdingPose& pose, const std::string& member) {
    const auto it = std::find_if(pose.parts.begin(), pose.parts.end(),
                                 [&](const PosedPart& p) { return p.member == member; });
    REQUIRE(it != pose.parts.end());
    return *it;
}

/// A template from one of the generated fixture files.
WorkholdingPackage fixture(const char* file) {
    return loadWorkholdingFile(kFixtures / file);
}

// Stock 102 x 62 x 31 in the WCS, its top at Z 0 (block_pocket's offset stock).
const geom3d::Aabb3 kStock{Vec3(0, 0, -31), Vec3(102, 62, 0)};

} // namespace

TEST_CASE("version 1 vises migrate and hold the stock as before", "[document][workholding][io]") {
    const WorkholdingTemplate w = workholdingFromJson(v1Vise(), "vise");
    CHECK(w.validate().empty());
    REQUIRE(w.members.size() == 1);
    CHECK(w.members[0].name == "Moving jaw");
    CHECK_THAT(w.members[0].minTravel, WithinAbs(-50.0, 1e-9));
    CHECK_THAT(w.members[0].maxTravel, WithinAbs(100.0, 1e-9));
    REQUIRE(w.parts.size() == 3);
    CHECK(w.parts[1].member.empty());
    CHECK(w.parts[2].member == "Moving jaw");
    REQUIRE(w.holdings.size() == 1);
    CHECK(w.holdings[0].kind == HoldingKind::Jaws);

    SetupWorkholding placement;
    placement.templateId = w.id;
    placement.gripDepth = 8.0;
    const WorkholdingPose pose = poseWorkholding(w, placement, kStock);
    CHECK_THAT(pose.opening, WithinAbs(102.0, 1e-9));
    // The old datum (fixed jaw face, jaw top, across the middle) at the stock's -X side.
    CHECK(near(pose.templateToWcs * Vec3(0, 20, 70), Vec3(0, 31, -23)));
    CHECK(near(partOn(pose, "Moving jaw").toWcs * Vec3(0, 70, 70), Vec3(102, 31, -23)));
    CHECK(partOn(pose, "").toWcs.isApprox(pose.templateToWcs));

    // Self-centring: both jaws travel half the change, the stock stays centred.
    const WorkholdingTemplate c = workholdingFromJson(v1Vise("self_centring"), "centring");
    CHECK(c.validate().empty());
    REQUIRE(c.members.size() == 2);
    CHECK(c.members[1].linkedTo == "Moving jaw");
    const WorkholdingPose centred = poseWorkholding(c, placement, kStock);
    CHECK_THAT(centred.travel.at("Moving jaw"), WithinAbs(26.0, 1e-9));
    CHECK_THAT(centred.travel.at("Opposite jaw"), WithinAbs(26.0, 1e-9));
    CHECK_THAT((partOn(centred, "Opposite jaw").toWcs * Vec3(0, 20, 70)).x(), WithinAbs(0.0, 1e-9));
    CHECK_THAT((partOn(centred, "Moving jaw").toWcs * Vec3(0, 70, 70)).x(), WithinAbs(102.0, 1e-9));
}

TEST_CASE("workholding templates: JSON round-trip and validation", "[document][workholding]") {
    WorkholdingTemplate w = workholdingFromJson(v1Vise(), "vise");
    WorkholdingDatum offset;
    offset.name = "Above the jaws";
    offset.kind = DatumKind::Offset;
    offset.from = "Jaw tops";
    offset.along = DatumAxis::Direction;
    offset.distance = 10.0;
    w.datums.push_back(offset);
    WorkholdingDatum middle;
    middle.name = "Centre";
    middle.kind = DatumKind::Midpoint;
    middle.from = "Fixed jaw face";
    middle.to = "Moving jaw face";
    w.datums.push_back(middle);
    w.parts[0].colour = 0x123456;
    w.parts[0].collides = false;
    w.mount = "Centre";
    CHECK(w.validate().empty());
    const Json doc = toJson(w);
    CHECK(doc.at("format") == "oxcam.workholding");
    CHECK(doc.at("version") == kWorkholdingVersion);
    CHECK(workholdingFromJson(doc, "vise") == w);

    SECTION("the kind of workholding is kept when set") {
        CHECK_FALSE(doc.contains("type")); // files written before it was kept have none
        CHECK_FALSE(workholdingFromJson(doc, "vise").type);
        for (const FixtureType type :
             {FixtureType::Vise, FixtureType::SelfCentringVise, FixtureType::Dovetail,
              FixtureType::Seat, FixtureType::Chuck, FixtureType::Collet, FixtureType::Custom}) {
            WorkholdingTemplate typed = w;
            typed.type = type;
            const Json typedDoc = toJson(typed);
            CHECK(typedDoc.at("type") == std::string(toString(type)));
            CHECK(workholdingFromJson(typedDoc, "vise") == typed);
            CHECK(fixtureTypeFrom(toString(type)) == type);
        }
        CHECK_FALSE(fixtureTypeFrom("magnet"));
        Json bad = doc;
        bad["type"] = "magnet";
        CHECK_THROWS_AS(workholdingFromJson(bad, "vise"), Error);
    }
    SECTION("schema violations are rejected") {
        Json bad = doc;
        bad["holdings"][0]["kind"] = "magnet";
        CHECK_THROWS_AS(workholdingFromJson(bad, "vise"), Error);
        bad = doc;
        bad["datums"][0]["kind"] = "guess";
        CHECK_THROWS_AS(workholdingFromJson(bad, "vise"), Error);
        bad = doc;
        bad["parts"] = Json::array();
        CHECK_THROWS_AS(workholdingFromJson(bad, "vise"), Error);
        bad = doc;
        bad["version"] = kWorkholdingVersion + 1; // newer than this build
        CHECK_THROWS_AS(workholdingFromJson(bad, "vise"), Error);
    }
    SECTION("template problems") {
        WorkholdingTemplate t = w;
        t.parts[2].member = "Clamp";
        CHECK_THAT(t.validate().front(), ContainsSubstring("no member 'Clamp'"));
        t = w;
        t.members[0].maxTravel = -60.0;
        CHECK_THAT(t.validate().front(), ContainsSubstring("largest travel"));
        t = w;
        t.datums.back().to = "Nowhere";
        CHECK_THAT(t.validate().front(), ContainsSubstring("does not exist"));
        t = w;
        t.datums.back().from = "Centre";
        CHECK_THAT(t.validate().front(), ContainsSubstring("from itself"));
        t = w;
        t.holdings[0].seat.clear();
        CHECK_THAT(t.validate().front(), ContainsSubstring("jaw tops"));
        t = w;
        t.holdings.clear();
        CHECK_THAT(t.validate().front(), ContainsSubstring("no stock holding"));
        t = w;
        t.members.push_back({"Follower", Vec3::UnitX(), 0, 10, "Ghost", 1.0});
        CHECK_THAT(t.validate().front(), ContainsSubstring("unknown member"));
    }
}

TEST_CASE("workholding files: archive round-trip and integrity", "[document][workholding]") {
    WorkholdingPackage pkg{workholdingFromJson(v1Vise(), "vise"), {}};
    for (auto& p : pkg.workholding.parts) {
        pkg.files.emplace(p.sha256, p.name); // sha256Hex(name) is the hash of these bytes
    }
    const std::string bytes = writeWorkholdingArchive(pkg);
    const WorkholdingPackage back = readWorkholdingArchive(bytes, "vise.ocamhold");
    CHECK(back.workholding == pkg.workholding);
    CHECK(back.files == pkg.files);

    const auto path = std::filesystem::temp_directory_path() / "oxcam_test_vise.ocamhold";
    saveWorkholdingFile(path, pkg);
    CHECK(loadWorkholdingFile(path).workholding == pkg.workholding);
    std::filesystem::remove(path);

    WorkholdingPackage missing = pkg;
    missing.files.erase(missing.files.begin());
    CHECK_THROWS_AS(writeWorkholdingArchive(missing), Error);
    WorkholdingPackage corrupt = pkg;
    corrupt.files.begin()->second = "tampered";
    CHECK_THROWS_AS(readWorkholdingArchive(writeWorkholdingArchive(corrupt), "x"), Error);
    CHECK_THROWS_AS(readWorkholdingArchive("not a zip", "x"), Error);
}

TEST_CASE("datums from picked geometry and from each other", "[document][workholding]") {
    using namespace fixtures::plate;
    const WorkholdingPackage pkg = fixture("plate.ocamhold");
    const WorkholdingTemplate& w = pkg.workholding;
    CancelToken cancel;
    NullProgress progress;
    const cad::Model plate =
        cad::Model::importStepData(pkg.files.at(w.parts[0].sha256), "plate", cancel, progress);
    const cad::Model pin =
        cad::Model::importStepData(pkg.files.at(w.parts[1].sha256), "pin", cancel, progress);

    // The plate's top: its centre and outward normal, exactly.
    const WorkholdingDatum* top = w.findDatum("Top");
    REQUIRE(top);
    CHECK(top->shape == DatumShape::Plane);
    CHECK(near(top->point, Vec3(kLength / 2, kWidth / 2, kThickness)));
    CHECK(near(top->direction, Vec3::UnitZ()));
    // The front edge along X.
    const WorkholdingDatum* edge = w.findDatum("Front edge");
    REQUIRE(edge);
    CHECK(edge->shape == DatumShape::Line);
    CHECK_THAT(std::abs(edge->direction.x()), WithinAbs(1.0, 1e-9));
    CHECK(near(edge->point, Vec3(kLength / 2, 0, kThickness)));

    // The pin's round face: its axis; a point clicked on the plate's top; a vertex.
    bool foundAxis = false;
    for (int f = 1; f <= cad::subShapeCount(pin, cad::SubShapeType::Face); ++f) {
        const WorkholdingDatum d = pickedDatum("Pin", w.parts[1], pin, cad::SubShapeType::Face, f);
        if (d.shape == DatumShape::Axis) {
            foundAxis = true;
            CHECK_THAT(d.point.x(), WithinAbs(kPinX, 1e-6));
            CHECK_THAT(d.point.y(), WithinAbs(kPinY, 1e-6));
            CHECK_THAT(std::abs(d.direction.z()), WithinAbs(1.0, 1e-9));
        }
    }
    CHECK(foundAxis);
    const WorkholdingDatum onTop =
        pickedDatum("Clicked", w.parts[0], plate, cad::SubShapeType::Face, top->index,
                    Vec3(30, 40, kThickness + 0.3));
    CHECK(onTop.shape == DatumShape::Point);
    CHECK(near(onTop.point, Vec3(30, 40, kThickness)));
    CHECK(near(onTop.direction, Vec3::UnitZ()));
    const WorkholdingDatum corner =
        pickedDatum("Vertex", w.parts[0], plate, cad::SubShapeType::Vertex, 1);
    CHECK(corner.shape == DatumShape::Point);
    CHECK(corner.direction.isZero());

    // Offsets and midpoints follow their datums.
    WorkholdingTemplate t = w;
    WorkholdingDatum up;
    up.name = "Up 5";
    up.kind = DatumKind::Offset;
    up.from = "Top";
    up.along = DatumAxis::Direction;
    up.distance = 5.0;
    t.datums.push_back(up);
    WorkholdingDatum mid;
    mid.name = "Mid";
    mid.kind = DatumKind::Midpoint;
    mid.from = "Top";
    mid.to = "Front edge";
    t.datums.push_back(mid);
    CHECK(near(datumAt(t, "Up 5", {}).point, Vec3(kLength / 2, kWidth / 2, kThickness + 5)));
    CHECK(near(datumAt(t, "Mid", {}).point, Vec3(kLength / 2, kWidth / 4, kThickness)));
    CHECK_THROWS_WITH(datumAt(t, "Nowhere", {}), ContainsSubstring("no datum"));
}

TEST_CASE("a standard vise from one STEP file closes on the stock", "[document][workholding]") {
    using namespace fixtures::vise;
    CancelToken cancel;
    NullProgress progress;
    // Every body of the file a part.
    const auto bodies = cad::importStepAssembly(kFixtures / "vise_assembly.step", cancel, progress);
    REQUIRE(bodies.size() == 3);
    WorkholdingPackage pkg;
    std::vector<std::pair<WorkholdingPart, geom3d::Aabb3>> parts;
    for (const auto& b : bodies) {
        parts.emplace_back(addWorkholdingPart(pkg, b.name, b.model), b.model.info().bounds);
    }
    std::string why;
    const auto w = viseTemplate("Vise", {parts, parts[1].first.id, parts[2].first.id, false},
                                Vec3::UnitY(), Vec3::UnitZ(), kMaxOpening, &why);
    REQUIRE(w);
    CHECK(w->validate().empty());
    CHECK(near(datumAt(*w, "Fixed jaw face", {}).point, Vec3(0, kFixedFace, kJawTop)));
    CHECK(near(datumAt(*w, "Moving jaw face", {}).point,
               Vec3(0, kFixedFace + kModelledOpening, kJawTop)));
    CHECK(near(datumAt(*w, "Bottom centre", {}).point, Vec3(0, kBaseLength / 2 - 10, 0)));
    // Wrong way round, or no fixed jaw.
    CHECK_FALSE(viseTemplate("Vise", {parts, parts[1].first.id, parts[2].first.id, false},
                             -Vec3::UnitY(), Vec3::UnitZ(), kMaxOpening, &why));
    CHECK_THAT(why, ContainsSubstring("side"));
    CHECK_FALSE(viseTemplate("Vise", {parts, Uuid::generate(), parts[2].first.id, false},
                             Vec3::UnitY(), Vec3::UnitZ(), kMaxOpening, &why));
    CHECK_THAT(why, ContainsSubstring("fixed jaw"));

    SetupWorkholding placement;
    placement.templateId = w->id;
    placement.gripDepth = kGripDepth;
    SECTION("jaws along WCS Y, closed on the stock, the fixed jaw on its side") {
        placement.rotation = 90;
        placement.shift = 5.0;
        const WorkholdingPose pose = poseWorkholding(*w, placement, kStock);
        CHECK_THAT(pose.opening, WithinAbs(62.0, 1e-9));
        CHECK_THAT(pose.travel.at("Moving jaw"), WithinAbs(12.0, 1e-9));
        // Template Y (the jaws' opening) is WCS Y; across the jaws is WCS -X, shifted 5 mm.
        CHECK(
            near(pose.templateToWcs * Vec3(0, kFixedFace, kJawTop), Vec3(56, 0, -31 + kGripDepth)));
        CHECK_THAT((partOn(pose, "Moving jaw").toWcs * Vec3(0, 70, 70)).y(), WithinAbs(62, 1e-9));
        CHECK(near(pose.mount, pose.templateToWcs * Vec3(0, kBaseLength / 2 - 10, 0)));
    }
    SECTION("a typed opening") {
        placement.jaws = JawSetting::Opening;
        placement.opening = 120.0;
        WorkholdingPose pose = poseWorkholding(*w, placement, kStock);
        CHECK_THAT((partOn(pose, "Moving jaw").toWcs * Vec3(0, 70, 70)).x(),
                   WithinAbs(120.0, 1e-9));
        CHECK(pose.warnings.empty());
        placement.opening = 90.0; // closer than the stock is wide
        pose = poseWorkholding(*w, placement, kStock);
        REQUIRE(pose.warnings.size() == 1);
        CHECK_THAT(pose.warnings.front(), ContainsSubstring("closer than the stock"));
        placement.opening = 160.0;
        CHECK_THROWS_WITH(poseWorkholding(*w, placement, kStock),
                          StartsWith("the jaws can't reach 160.000 mm: they open "));
        // Posed as far as it goes: the moving jaw at the end of its travel, drawn in error.
        pose = poseWorkholding(*w, placement, kStock, nullptr, std::nullopt, true);
        REQUIRE(pose.outOfReach);
        CHECK(pose.outOfReach->kind == WorkholdingReach::Kind::Open);
        CHECK(pose.outOfReach->wanted == 160.0);
        const WorkholdingMember& moving = w->members.front();
        CHECK(pose.travel.at(moving.name) == Approx(moving.maxTravel));
        CHECK(std::any_of(pose.parts.begin(), pose.parts.end(),
                          [](const PosedPart& part) { return part.outOfReach; }));
        CHECK(std::all_of(pose.parts.begin(), pose.parts.end(), [](const PosedPart& part) {
            return part.outOfReach == !part.member.empty();
        }));
        CHECK_THAT(reachMessage(*pose.outOfReach, LengthUnit::Inch),
                   StartsWith("the jaws can't reach 6.299 in: they open "));
    }
    SECTION("stock wider than the vise opens") {
        WorkholdingTemplate small = *w;
        small.members[0].maxTravel = 30.0;
        CHECK_THROWS_WITH(poseWorkholding(small, placement, kStock),
                          StartsWith("the jaws can't reach 102.000 mm"));
    }
}

TEST_CASE("a self-centring vise centres the stock", "[document][workholding]") {
    using namespace fixtures::selfcentring;
    const WorkholdingTemplate w = fixture("selfcentring.ocamhold").workholding;
    CHECK(w.validate().empty());
    SetupWorkholding placement;
    placement.templateId = w.id;
    placement.rotation = 90;
    placement.gripDepth = 6.0;
    for (const double width : {40.0, 62.0, 110.0}) {
        const geom3d::Aabb3 stock{Vec3(0, 0, -20), Vec3(80, width, 0)};
        const WorkholdingPose pose = poseWorkholding(w, placement, stock);
        // Both jaws travel half the change; the stock's centre is the vise's centre.
        CHECK_THAT(pose.travel.at("Moving jaw"), WithinAbs((width - kModelledOpening) / 2, 1e-9));
        CHECK_THAT(pose.travel.at("Opposite jaw"), WithinAbs((width - kModelledOpening) / 2, 1e-9));
        const Vec3 centre = pose.templateToWcs.inverse() * Vec3(40, width / 2, -20);
        CHECK_THAT(centre.y(), WithinAbs(0.0, 1e-9));
        CHECK_THAT(centre.z(), WithinAbs(kJawTop - 6.0, 1e-9));
        CHECK_THAT((partOn(pose, "Moving jaw").toWcs * Vec3(0, kModelledOpening / 2, kJawTop)).y(),
                   WithinAbs(width, 1e-9));
    }
    // Wider than it opens.
    CHECK_THROWS_WITH(poseWorkholding(w, placement, {Vec3(0, 0, -20), Vec3(80, 130, 0)}),
                      StartsWith("the jaws can't reach 130.000 mm"));
}

TEST_CASE("a dovetail fixture seats the stock's tenon", "[document][workholding]") {
    using namespace fixtures::dovetail;
    const WorkholdingTemplate w = fixture("dovetail.ocamhold").workholding;
    CHECK(w.validate().empty());
    REQUIRE(w.findDatum("Fixed flank"));
    CHECK(w.findDatum("Fixed flank")->kind == DatumKind::Picked);
    SetupWorkholding placement;
    placement.templateId = w.id;
    placement.rotation = 90; // the stock's WCS Y across the dovetail
    const geom3d::Aabb3 stock{Vec3(0, 0, -20), Vec3(60, 40, 0)};

    // As modelled: a 30 mm tenon, nothing moves; the tenon's bottom 5 mm below the seat,
    // centred between the flanks and along the fixture.
    WorkholdingPose pose = poseWorkholding(w, placement, stock);
    CHECK_THAT(pose.opening, WithinAbs(kModelledWidth, 1e-6));
    CHECK_THAT(pose.travel.at("Moving jaw"), WithinAbs(0.0, 1e-6));
    CHECK(near(pose.templateToWcs.inverse() * Vec3(30, 20, -20), Vec3(0, 0, kSeat - kDepth), 1e-6));

    // A 34 mm tenon: the moving flank opens 4 mm, the stock sits 2 mm towards it.
    placement.jaws = JawSetting::Opening;
    placement.opening = 34.0;
    pose = poseWorkholding(w, placement, stock);
    CHECK_THAT(pose.travel.at("Moving jaw"), WithinAbs(4.0, 1e-6));
    CHECK(near(pose.templateToWcs.inverse() * Vec3(30, 20, -20), Vec3(0, 2, kSeat - kDepth), 1e-6));
    placement.opening = 60.0;
    CHECK_THROWS_WITH(poseWorkholding(w, placement, stock),
                      StartsWith("the flanks can't hold a 60.000 mm tenon"));
}

TEST_CASE("a dovetail holding's tenon: its angles, width and locating slots",
          "[document][workholding][dovetail]") {
    using namespace fixtures::dovetail;
    WorkholdingTemplate w = fixture("dovetail.ocamhold").workholding;
    const StockHolding& holding = w.holdings.front();
    const double angle = degToRad(90.0 - kFlankAngle);

    // The angles are read from the flanks, the width between them as modelled.
    DovetailTenon t = dovetailTenon(w, holding);
    CHECK_THAT(t.angleA, WithinAbs(angle, 1e-9));
    CHECK_THAT(t.angleB, WithinAbs(angle, 1e-9));
    CHECK_THAT(t.width, WithinAbs(kModelledWidth, 1e-6));
    CHECK_THAT(t.depth, WithinAbs(kDepth, 1e-12));
    CHECK(t.slotOffsets.empty());
    CHECK_THAT(t.bottomWidth(),
               WithinAbs(kModelledWidth + 2.0 * kDepth * std::tan(degToRad(kFlankAngle)), 1e-6));
    // With the moving flank where a setup has it: the width the pose closes on.
    CHECK_THAT(dovetailTenon(w, holding, std::nullopt, {{"Moving jaw", 4.0}}).width,
               WithinAbs(kModelledWidth + 4.0, 1e-6));
    {
        // A flank shorter along the dovetail has its middle elsewhere along it: the same
        // planes, so the same angles and width.
        WorkholdingTemplate trimmed = w;
        const Vec3 up = trimmed.up.normalized();
        const Vec3 across =
            (datumAt(w, holding.faceB, {}).point - datumAt(w, holding.faceA, {}).point);
        const Vec3 along = up.cross(across - across.dot(up) * up).normalized();
        for (WorkholdingDatum& d : trimmed.datums) {
            if (d.name == holding.faceB) {
                const DatumValue at = datumAt(w, holding.faceB, {});
                d.kind = DatumKind::Typed;
                d.shape = DatumShape::Plane;
                d.part.reset();
                d.point = at.point + 40.0 * along;
                d.direction = at.direction;
            }
        }
        const DovetailTenon same = dovetailTenon(trimmed, trimmed.holdings.front());
        CHECK_THAT(same.angleA, WithinAbs(angle, 1e-9));
        CHECK_THAT(same.angleB, WithinAbs(angle, 1e-9));
        CHECK_THAT(same.width, WithinAbs(kModelledWidth, 1e-6));
    }
    // The holding's own width, then a setup's typed one.
    w.holdings.front().tenonWidth = 32.0;
    CHECK_THAT(dovetailTenon(w, holding).width, WithinAbs(32.0, 1e-12));
    CHECK_THAT(dovetailTenon(w, holding, 34.0).width, WithinAbs(34.0, 1e-12));

    SECTION("a file without slots is written as before; slots round-trip") {
        const Json plain = toJson(w);
        CHECK_FALSE(plain.at("holdings").at(0).contains("slot_width"));
        CHECK_FALSE(plain.at("holdings").at(0).contains("slot_offsets"));
        w.holdings.front().slotWidth = 8.0;
        w.holdings.front().slotOffsets = {-25.0, 25.0};
        CHECK(w.validate().empty());
        const WorkholdingTemplate back = workholdingFromJson(toJson(w), "test");
        CHECK(back == w);
        const DovetailTenon slotted = dovetailTenon(back, back.holdings.front());
        CHECK(slotted.slotOffsets == std::vector<double>{-25.0, 25.0});
        CHECK_THAT(slotted.slotWidth, WithinAbs(8.0, 1e-12));
    }
    SECTION("a slot stays at its pin when one flank moves") {
        // The pin 3 mm towards flank B from the middle as modelled. A 34 mm tenon opens the
        // moving flank 4 mm and the stock sits 2 mm towards it: the slot is 2 mm the other way
        // in the stock.
        w.holdings.front().slotWidth = 6.0;
        w.holdings.front().slotOffsets = {10.0};
        w.holdings.front().slotAcross = {3.0};
        w.holdings.front().tenonWidth = 0.0;
        CHECK_THAT(dovetailTenon(w, holding).slotAcross.at(0), WithinAbs(3.0, 1e-9));
        const double towards = holding.faceB == "Moving flank" ? 2.0 : -2.0;
        CHECK_THAT(dovetailTenon(w, holding, 34.0).slotAcross.at(0),
                   WithinAbs(3.0 - towards, 1e-6));
        // A pin on the middle as modelled has no position across in the file: it moves too.
        w.holdings.front().slotAcross = {0.0};
        const WorkholdingTemplate centred = workholdingFromJson(toJson(w), "test");
        CHECK(centred.holdings.front().slotAcross.empty());
        CHECK(dovetailTenon(centred, centred.holdings.front()).slotAcross.empty());
        const DovetailTenon opened = dovetailTenon(centred, centred.holdings.front(), 34.0);
        REQUIRE(opened.slotAcross.size() == 1);
        CHECK_THAT(opened.slotAcross[0], WithinAbs(-towards, 1e-6));
        w.holdings.front().slotAcross = {3.0};
        // The setup's own travels are where the closing starts, not where the slot is.
        CHECK_THAT(dovetailTenon(w, holding, 34.0, {{"Moving jaw", 1.0}}).slotAcross.at(0),
                   WithinAbs(3.0 - towards, 1e-6));
    }
    SECTION("slots are checked") {
        w.holdings.front().slotOffsets = {0.0};
        REQUIRE(w.validate().size() == 1);
        CHECK_THAT(w.validate().front(), ContainsSubstring("need a width"));
        w.holdings.front().slotWidth = 8.0;
        CHECK(w.validate().empty());
        w.holdings.front().slotOffsets = {0.0, 20.0, 5.0};
        REQUIRE(w.validate().size() == 1);
        CHECK_THAT(w.validate().front(), ContainsSubstring("two locating slots overlap"));
    }
    SECTION("a flank that leans away from the tenon is refused") {
        for (WorkholdingDatum& d : w.datums) {
            if (d.name == "Moving flank") {
                d.direction.z() = -d.direction.z();
            }
        }
        CHECK_THROWS_WITH(dovetailTenon(w, holding),
                          ContainsSubstring("'Moving flank' of 'Test dovetail' leans away"));
    }
    SECTION("only a dovetail has a tenon") {
        const WorkholdingTemplate vise = fixture("vise.ocamhold").workholding;
        CHECK_THROWS_WITH(dovetailTenon(vise, vise.holdings.front()),
                          ContainsSubstring("is not a dovetail"));
    }
}

namespace {

/// A one-piece dovetail (no member moves a flank) whose flanks are modelled asymmetrically about
/// its mount axis, as a vendor's model with its clamp flank a little open (#338): at the seat
/// (Z 0) flank A 12.317 mm and flank B 12.883 mm from the mount axis (X 0), 60° flanks, a 5 mm
/// tenon.
WorkholdingTemplate onePieceDovetail() {
    WorkholdingTemplate w;
    w.name = "One-piece dovetail";
    w.type = FixtureType::Dovetail;
    WorkholdingPart body; // one piece: nothing moves its flanks
    body.name = "Body";
    body.sha256 = std::string(64, '0');
    w.parts.push_back(body);
    const double s = std::sin(degToRad(60.0));
    const double c = std::cos(degToRad(60.0));
    const auto typed = [&](const char* name, DatumShape shape, const Vec3& point,
                           const Vec3& direction) {
        WorkholdingDatum d;
        d.name = name;
        d.kind = DatumKind::Typed;
        d.shape = shape;
        d.point = point;
        d.direction = direction;
        w.datums.push_back(d);
    };
    typed("Flank A", DatumShape::Plane, Vec3(-12.317, 0, 0), Vec3(s, 0, -c));
    typed("Flank B", DatumShape::Plane, Vec3(12.883, 0, 0), Vec3(-s, 0, -c));
    typed("Seat", DatumShape::Plane, Vec3(0, 0, 0), Vec3::UnitZ());
    typed("Mount", DatumShape::Point, Vec3(0, 0, -40), -Vec3::UnitZ());
    typed("Bore", DatumShape::Axis, Vec3(-0.5, 0, -10), Vec3::UnitZ());
    w.mount = "Mount";
    StockHolding h;
    h.name = "Dovetail";
    h.kind = HoldingKind::Dovetail;
    h.faceA = "Flank A";
    h.faceB = "Flank B";
    h.seat = "Seat";
    h.depth = 5.0;
    w.holdings.push_back(h);
    return w;
}

/// Where a pose holds the middle of the stock's bottom (`stock`), template X.
double heldAcross(const WorkholdingPose& pose, const geom3d::Aabb3& stock) {
    const Vec3 bottom(0.5 * (stock.min.x() + stock.max.x()), 0.5 * (stock.min.y() + stock.max.y()),
                      stock.min.z());
    return (pose.templateToWcs.inverse() * bottom).x();
}

} // namespace

TEST_CASE("a dovetail's fixed flank and centre locate the stock (#338)",
          "[document][workholding][dovetail]") {
    WorkholdingTemplate w = onePieceDovetail();
    REQUIRE(w.validate().empty());
    StockHolding& h = w.holdings.front();
    SetupWorkholding placement;
    placement.templateId = w.id;
    const geom3d::Aabb3 stock{Vec3(-20, -15, -20), Vec3(20, 15, 0)};

    // Self-centring, as before: the middle between the flanks as modelled, 0.283 mm off the
    // mount axis. Off a rotary mount there is no centre to say it of.
    WorkholdingPose pose = poseWorkholding(w, placement, stock);
    CHECK_THAT(pose.opening, WithinAbs(25.2, 1e-9));
    CHECK_THAT(heldAcross(pose, stock), WithinAbs(0.283, 1e-9));
    CHECK(pose.warnings.empty());
    CHECK(pose.offCentre.empty());
    REQUIRE(pose.held);
    CHECK(near(*pose.held, Vec3(0.283, 0, -5), 1e-9));
    CHECK_FALSE(dovetailOffCentre(w, h).has_value());
    // On a rotary mount its mount axis is its centre: said, with the offset.
    pose = poseWorkholding(w, placement, stock, nullptr, std::nullopt, false, true);
    CHECK_THAT(heldAcross(pose, stock), WithinAbs(0.283, 1e-9));
    REQUIRE(pose.warnings.size() == 1);
    CHECK(pose.warnings.front() == pose.offCentre);
    CHECK_THAT(pose.offCentre,
               Equals("the stock's middle is 0.283 mm off the centre of 'One-piece dovetail'"));
    CHECK_THAT(dovetailOffCentre(w, h, std::nullopt, {}, true).value_or(-1.0),
               WithinAbs(0.283, 1e-9));

    SECTION("flank A fixed: the stock is placed from it") {
        h.fixedFlank = FixedFlank::FlankA;
        // Off a rotary mount, no centre: the width between the flanks, so the same place.
        CHECK_THAT(dovetailWidth(w, h), WithinAbs(25.2, 1e-9));
        pose = poseWorkholding(w, placement, stock);
        CHECK_THAT(heldAcross(pose, stock), WithinAbs(0.283, 1e-9));
        // On a rotary mount the width defaults to the one centred on the mount axis.
        CHECK_THAT(dovetailWidth(w, h, {}, true), WithinAbs(24.634, 1e-9));
        CHECK_THAT(dovetailTenon(w, h, std::nullopt, {}, true).width, WithinAbs(24.634, 1e-9));
        pose = poseWorkholding(w, placement, stock, nullptr, std::nullopt, false, true);
        CHECK_THAT(pose.opening, WithinAbs(24.634, 1e-9));
        CHECK_THAT(heldAcross(pose, stock), WithinAbs(0.0, 1e-9));
        CHECK(pose.warnings.empty());
        CHECK_THAT(dovetailOffCentre(w, h, std::nullopt, {}, true).value_or(-1.0),
                   WithinAbs(0.0, 1e-9));
        // A typed width still wins: half of it from flank A, and off the centre.
        placement.jaws = JawSetting::Opening;
        placement.opening = 24.0;
        pose = poseWorkholding(w, placement, stock, nullptr, std::nullopt, false, true);
        CHECK_THAT(heldAcross(pose, stock), WithinAbs(-0.317, 1e-9));
        CHECK_THAT(pose.offCentre, ContainsSubstring("0.317 mm off the centre"));
        // Flank B must open to the tenon: modelled 25.2 mm apart, it does not hold 26 mm.
        placement.opening = 26.0;
        CHECK_THROWS_WITH(poseWorkholding(w, placement, stock),
                          StartsWith("the flanks can't hold a 26.000 mm tenon"));
        pose = poseWorkholding(w, placement, stock, nullptr, std::nullopt, true);
        REQUIRE(pose.outOfReach);
        CHECK(pose.outOfReach->kind == WorkholdingReach::Kind::Tenon);
    }
    SECTION("flank B fixed") {
        h.fixedFlank = FixedFlank::FlankB;
        CHECK_THAT(dovetailWidth(w, h, {}, true), WithinAbs(25.766, 1e-9));
        // Wider than flank A opens as modelled: refused.
        CHECK_THROWS_WITH(poseWorkholding(w, placement, stock, nullptr, std::nullopt, false, true),
                          StartsWith("the flanks can't hold a 25.766 mm tenon"));
        placement.jaws = JawSetting::Opening;
        placement.opening = 25.0;
        pose = poseWorkholding(w, placement, stock);
        CHECK_THAT(heldAcross(pose, stock), WithinAbs(12.883 - 12.5, 1e-9));
    }
    SECTION("a picked centre: a bore") {
        h.fixedFlank = FixedFlank::FlankA;
        h.centre = "Bore";
        CHECK(w.validate().empty());
        // Whatever the mount: 2 x 11.817 mm, centred on the bore.
        for (const bool rotary : {false, true}) {
            CHECK_THAT(dovetailWidth(w, h, {}, rotary), WithinAbs(23.634, 1e-9));
            pose = poseWorkholding(w, placement, stock, nullptr, std::nullopt, false, rotary);
            CHECK_THAT(heldAcross(pose, stock), WithinAbs(-0.5, 1e-9));
            CHECK(pose.warnings.empty());
        }
        // Self-centring on the bore: 0.783 mm off it.
        h.fixedFlank = FixedFlank::None;
        pose = poseWorkholding(w, placement, stock);
        CHECK_THAT(pose.offCentre, ContainsSubstring("0.783 mm off the centre"));
        // A centre outside the fixed flank is refused; an unknown one is an issue.
        h.fixedFlank = FixedFlank::FlankA;
        for (WorkholdingDatum& d : w.datums) {
            if (d.name == "Bore") {
                d.point.x() = -13.0;
            }
        }
        CHECK_THROWS_WITH(dovetailWidth(w, h), ContainsSubstring("is not between its flanks"));
        h.centre = "Nothing";
        REQUIRE(w.validate().size() == 1);
        CHECK_THAT(w.validate().front(), ContainsSubstring("no datum 'Nothing'"));
    }
    SECTION("written only when set; read back") {
        CHECK_FALSE(toJson(w).at("holdings").at(0).contains("fixed_flank"));
        CHECK_FALSE(toJson(w).at("holdings").at(0).contains("centre"));
        h.fixedFlank = FixedFlank::FlankB;
        h.centre = "Bore";
        const Json j = toJson(w);
        CHECK(j.at("version") == kWorkholdingVersion);
        CHECK(j.at("holdings").at(0).at("fixed_flank") == "b");
        CHECK(j.at("holdings").at(0).at("centre") == "Bore");
        CHECK(workholdingFromJson(j, "test") == w);
        h.fixedFlank = FixedFlank::FlankA;
        CHECK(workholdingFromJson(toJson(w), "test") == w);
    }
}

TEST_CASE("a slot stays at its pin when a fixed flank locates another width (#338)",
          "[document][workholding][dovetail]") {
    WorkholdingTemplate w = onePieceDovetail();
    StockHolding& h = w.holdings.front();
    h.slotWidth = 6.0;
    h.slotOffsets = {10.0};
    h.slotAcross = {3.0}; // from the middle as modelled, X 0.283
    h.fixedFlank = FixedFlank::FlankA;
    // The tenon centred on the mount axis: its middle 0.283 mm towards flank A, the pin that much
    // further towards flank B from it.
    const DovetailTenon t = dovetailTenon(w, h, std::nullopt, {}, true);
    CHECK_THAT(t.slotAcross.at(0), WithinAbs(3.283, 1e-9));
    // As modelled: where it was.
    CHECK_THAT(dovetailTenon(w, h).slotAcross.at(0), WithinAbs(3.0, 1e-9));
}

TEST_CASE("a dovetail's fixed flank stays put when the other flank closes (#338)",
          "[document][workholding][dovetail]") {
    // The one-piece dovetail with a clamp that moves one flank across it.
    WorkholdingTemplate w = onePieceDovetail();
    WorkholdingMember clamp;
    clamp.name = "Clamp";
    clamp.direction = Vec3::UnitX();
    clamp.minTravel = -5.0;
    clamp.maxTravel = 5.0;
    w.members.push_back(clamp);
    StockHolding& h = w.holdings.front();
    SetupWorkholding placement;
    placement.templateId = w.id;
    const geom3d::Aabb3 stock{Vec3(-20, -15, -20), Vec3(20, 15, 0)};
    const auto clampOn = [&](const std::string& flank) {
        for (WorkholdingDatum& d : w.datums) {
            d.member = d.name == flank ? "Clamp" : "";
        }
    };

    SECTION("the clamp on flank B, flank A fixed: B closes, the stock on the mount axis") {
        clampOn("Flank B");
        REQUIRE(w.validate().empty());
        h.fixedFlank = FixedFlank::FlankA;
        const WorkholdingPose pose =
            poseWorkholding(w, placement, stock, nullptr, std::nullopt, false, true);
        CHECK_THAT(pose.opening, WithinAbs(24.634, 1e-9));
        CHECK_THAT(heldAcross(pose, stock), WithinAbs(0.0, 1e-9));
        CHECK(pose.offCentre.empty());
    }
    SECTION("the clamp on flank A, flank B fixed: A closes, the stock on the mount axis") {
        clampOn("Flank A");
        REQUIRE(w.validate().empty());
        h.fixedFlank = FixedFlank::FlankB;
        const WorkholdingPose pose =
            poseWorkholding(w, placement, stock, nullptr, std::nullopt, false, true);
        CHECK_THAT(pose.opening, WithinAbs(25.766, 1e-9));
        CHECK_THAT(heldAcross(pose, stock), WithinAbs(0.0, 1e-9));
        CHECK(pose.offCentre.empty());
    }
    SECTION("a centre the clamp carries: refused, it would move as the flanks close") {
        clampOn("Flank B");
        for (WorkholdingDatum& d : w.datums) {
            if (d.name == "Bore") {
                d.member = "Clamp";
            }
        }
        REQUIRE(w.validate().empty());
        h.fixedFlank = FixedFlank::FlankA;
        h.centre = "Bore";
        CHECK_THROWS_WITH(
            poseWorkholding(w, placement, stock),
            ContainsSubstring("the centre 'Bore' of 'One-piece dovetail' moves with 'Clamp'"));
        // On the fixture's body it is the centre, the stock on it.
        clampOn("Flank B");
        const WorkholdingPose pose = poseWorkholding(w, placement, stock);
        CHECK_THAT(heldAcross(pose, stock), WithinAbs(-0.5, 1e-9));
        CHECK(pose.offCentre.empty());
    }
    SECTION("a centre made from a point the clamp carries: refused too") {
        clampOn("Flank B");
        WorkholdingDatum pin;
        pin.name = "Clamp pin";
        pin.kind = DatumKind::Typed;
        pin.shape = DatumShape::Axis;
        pin.point = Vec3(0.5, 0, -10);
        pin.direction = Vec3::UnitZ();
        pin.member = "Clamp";
        w.datums.push_back(pin);
        WorkholdingDatum mid;
        mid.name = "Mid";
        mid.kind = DatumKind::Midpoint;
        mid.from = "Bore";
        mid.to = "Clamp pin";
        w.datums.push_back(mid);
        REQUIRE(w.validate().empty());
        h.fixedFlank = FixedFlank::FlankA;
        h.centre = "Mid";
        CHECK_THROWS_WITH(
            poseWorkholding(w, placement, stock),
            ContainsSubstring("the centre 'Mid' of 'One-piece dovetail' moves with 'Clamp'"));
        // Midway between two points of the body: it stays, and the stock is on it.
        w.datums.back().to = "Mount";
        const WorkholdingPose pose = poseWorkholding(w, placement, stock);
        CHECK_THAT(heldAcross(pose, stock), WithinAbs(-0.25, 1e-9));
        CHECK(pose.offCentre.empty());
    }
    SECTION("the clamp on the fixed flank: refused, it would move the stock off the centre") {
        clampOn("Flank B");
        REQUIRE(w.validate().empty());
        h.fixedFlank = FixedFlank::FlankB;
        CHECK_THROWS_WITH(
            poseWorkholding(w, placement, stock, nullptr, std::nullopt, false, true),
            ContainsSubstring("the fixed flank 'Flank B' of 'One-piece dovetail' moves"));
    }
}

TEST_CASE("a dovetail's opening range is its closing flank's (#338)",
          "[document][workholding][dovetail]") {
    // A clamp on each flank, each moving on its own: A by 1 mm either way, B by 5.
    WorkholdingTemplate w = onePieceDovetail();
    for (const auto& [name, reach] : {std::pair{"Clamp A", 1.0}, std::pair{"Clamp B", 5.0}}) {
        WorkholdingMember m;
        m.name = name;
        m.direction = Vec3::UnitX();
        m.minTravel = -reach;
        m.maxTravel = reach;
        w.members.push_back(m);
    }
    for (WorkholdingDatum& d : w.datums) {
        d.member = d.name == "Flank A" ? "Clamp A" : d.name == "Flank B" ? "Clamp B" : "";
    }
    REQUIRE(w.validate().empty());
    StockHolding& h = w.holdings.front();
    // Self-centring, and flank A fixed: flank B closes, its 25.2 ± 5 mm.
    auto range = openingRange(w, h, {});
    REQUIRE(range);
    CHECK_THAT(range->first, WithinAbs(20.2, 1e-9));
    CHECK_THAT(range->second, WithinAbs(30.2, 1e-9));
    h.fixedFlank = FixedFlank::FlankA;
    range = openingRange(w, h, {});
    REQUIRE(range);
    CHECK_THAT(range->first, WithinAbs(20.2, 1e-9));
    // Flank B fixed: flank A closes, its 25.2 ± 1 mm, and a range set is flank A's.
    h.fixedFlank = FixedFlank::FlankB;
    range = openingRange(w, h, {});
    REQUIRE(range);
    CHECK_THAT(range->first, WithinAbs(24.2, 1e-9));
    CHECK_THAT(range->second, WithinAbs(26.2, 1e-9));
    setOpeningRange(w, h, 23.0, 27.0);
    CHECK_THAT(w.findMember("Clamp A")->minTravel, WithinAbs(-1.8, 1e-9));
    CHECK_THAT(w.findMember("Clamp A")->maxTravel, WithinAbs(2.2, 1e-9));
    CHECK(w.findMember("Clamp B")->maxTravel == 5.0);
}

TEST_CASE("a dovetail's tenon stays clear of the fixture's floor",
          "[document][workholding][dovetail]") {
    using namespace fixtures::dovetail;
    CancelToken cancel;
    NullProgress progress;
    WorkholdingPackage package = fixture("dovetail.ocamhold");
    const auto models = importWorkholdingBodies(package, cancel, progress);
    WorkholdingTemplate& w = package.workholding;
    StockHolding& h = w.holdings.front();
    const PartModelFn modelOf = [&](const WorkholdingPart& p) -> const cad::Model* {
        const auto it = models.find(p.sha256);
        return it == models.end() ? nullptr : &it->second;
    };
    // The floor is where the flanks end: the base's top, below the seat.
    const std::optional<double> measured = dovetailFloorDepth(w, h, modelOf);
    REQUIRE(measured);
    const double floor = *measured;
    CHECK_THAT(floor, WithinAbs(kSeat - kBaseTop, 1e-6));
    // Not measured (no model, no dovetail) is not a floor of 0.
    CHECK_FALSE(dovetailFloorDepth(w, h, [](const WorkholdingPart&) { return nullptr; }));
    CHECK_FALSE(
        dovetailFloorDepth(w, fixture("vise.ocamhold").workholding.holdings.front(), modelOf));
    {
        // Flanks that end at the seat or above it: measured, and 0.
        WorkholdingTemplate high = w;
        for (WorkholdingDatum& d : high.datums) {
            if (d.name == h.seat) {
                d.kind = DatumKind::Typed;
                d.shape = DatumShape::Plane;
                d.part.reset();
                d.point = (kBaseTop - 1.0) * high.up.normalized();
                d.direction = high.up.normalized();
            }
        }
        CHECK(dovetailFloorDepth(high, high.holdings.front(), modelOf) == 0.0);
    }

    h.floorDepth = floor;
    // A typed depth that leaves the clearance (0.5 mm unless set) is kept.
    CHECK(h.floorClearance == 0.5);
    CHECK_THAT(dovetailTenon(w, h).depth, WithinAbs(kDepth, 1e-12));
    // None typed: down to the floor, less the clearance.
    h.depth = 0.0;
    CHECK(w.validate().empty());
    CHECK_THAT(dovetailTenon(w, h).depth, WithinAbs(floor - 0.5, 1e-9));
    h.floorClearance = 1.5;
    CHECK_THAT(dovetailTenon(w, h).depth, WithinAbs(floor - 1.5, 1e-9));
    {
        // The stock's bottom is that far below the seat, its shoulder on the seat.
        SetupWorkholding placement;
        placement.templateId = w.id;
        const geom3d::Aabb3 stock{Vec3(0, 0, -25), Vec3(60, 80, 0)};
        const WorkholdingPose pose = poseWorkholding(w, placement, stock);
        const Vec3 bottom = pose.templateToWcs.inverse() * Vec3(30, 40, -25);
        CHECK_THAT(bottom.z(), WithinAbs(kSeat - (floor - 1.5), 1e-9));
        CHECK(bottom.z() > kBaseTop + 1.0);
    }
    // In the file with the holding, read back.
    {
        const Json j = toJson(w);
        CHECK_THAT(j.at("holdings").at(0).at("floor_depth").get<double>(), WithinAbs(floor, 1e-9));
        CHECK(j.at("holdings").at(0).at("floor_clearance") == 1.5);
        h.slotWidth = 6.0;
        h.slotOffsets = {-20.0, 20.0};
        h.slotAcross = {10.0, -10.0};
        CHECK(w.validate().empty());
        const WorkholdingTemplate back = workholdingFromJson(toJson(w), "test");
        CHECK(back == w);
        CHECK(dovetailTenon(back, back.holdings.front()).slotAcross ==
              std::vector<double>{10.0, -10.0});
        h.slotAcross = {10.0};
        REQUIRE(w.validate().size() == 1);
        CHECK_THAT(w.validate().front(), ContainsSubstring("across the dovetail"));
        h.slotAcross.clear();
    }
    h.floorClearance = 0.5;
    // A typed depth nearer the floor than the clearance is refused, with the numbers.
    h.depth = floor - 0.2;
    CHECK_THROWS_WITH(dovetailTenon(w, h),
                      ContainsSubstring("leaves less than the floor clearance of 0.500 mm"));
    // The fixture itself stays usable (one from before the floor was read, with plain stock).
    CHECK(w.validate().empty());
    {
        // A record with a floor and no depth has none typed.
        Json j = toJson(w);
        j.at("holdings").at(0).erase("depth");
        CHECK(workholdingFromJson(j, "test").holdings.front().depth == 0.0);
        j.at("holdings").at(0).erase("floor_depth");
        CHECK(workholdingFromJson(j, "test").holdings.front().depth == StockHolding().depth);
    }
    // A clearance that leaves nothing, and no depth at all.
    h.depth = 0.0;
    h.floorClearance = floor + 1.0;
    CHECK_THROWS_WITH(dovetailTenon(w, h), ContainsSubstring("leaves no tenon"));
    h.floorClearance = 0.5;
    h.floorDepth = 0.0;
    CHECK_THROWS_WITH(dovetailTenon(w, h), ContainsSubstring("has no tenon depth"));
    CHECK_FALSE(w.validate().empty());
}

TEST_CASE("stock prepared for a dovetail holding", "[document][workholding][dovetail]") {
    using namespace fixtures::dovetail;
    WorkholdingTemplate w = fixture("dovetail.ocamhold").workholding;
    DovetailTenon t = dovetailTenon(w, w.holdings.front());
    const Vec3 size(60.0, 80.0, 25.0);
    const double cot = std::tan(degToRad(kFlankAngle)); // of the dovetail angle
    const double bottom = t.bottomWidth();
    const double tenonArea = 0.5 * (t.width + bottom) * kDepth;
    const double body = size.x() * (size.z() - kDepth);
    // The faces with a normal, as (normal, a point's height) pairs.
    const auto planes = [](const cad::Model& m) {
        std::vector<cad::SubShapeGeometry> out;
        for (int f = 1; f <= cad::subShapeCount(m, cad::SubShapeType::Face); ++f) {
            out.push_back(cad::subShapeGeometry(m, cad::SubShapeType::Face, f));
            CHECK(out.back().kind == cad::SubShapeGeometry::Kind::Plane);
        }
        return out;
    };
    const auto has = [](const std::vector<cad::SubShapeGeometry>& faces, const Vec3& normal) {
        return std::any_of(faces.begin(), faces.end(),
                           [&](const auto& f) { return near(f.direction, normal, 1e-9); });
    };

    SECTION("the tenon, centred on the stock's bottom middle") {
        const cad::Model blank = dovetailBlank(t, size);
        const cad::ModelInfo info = blank.info();
        CHECK(info.solids == 1);
        CHECK(info.faces == 10);
        CHECK_THAT(info.volume, WithinAbs((body + tenonArea) * size.y(), 1e-6));
        CHECK(near(info.bounds.min, Vec3(-30, -40, 0), 1e-6));
        CHECK(near(info.bounds.max, Vec3(30, 40, 25), 1e-6));
        // The tenon's flanks face out and up, against the fixture's flanks.
        const auto faces = planes(blank);
        const double a = degToRad(90.0 - kFlankAngle);
        CHECK(has(faces, Vec3(-std::sin(a), 0, std::cos(a))));
        CHECK(has(faces, Vec3(std::sin(a), 0, std::cos(a))));
        // The shoulder is the tenon's depth above the bottom, wider than the tenon's bottom.
        CHECK(cad::containsPoint(blank, Vec3(bottom / 2.0 - 0.01, 0, 0.01)));
        CHECK_FALSE(cad::containsPoint(blank, Vec3(bottom / 2.0 + 0.01, 0, 0.01)));
        CHECK(cad::containsPoint(blank, Vec3(t.width / 2.0 - 0.01, 0, kDepth - 0.01)));
        CHECK_FALSE(cad::containsPoint(blank, Vec3(t.width / 2.0 + 0.01, 0, kDepth - 0.01)));
        CHECK(cad::containsPoint(blank, Vec3(29.9, 0, kDepth + 0.01)));
    }
    SECTION("flanks of different angles, one straight") {
        t.angleB = degToRad(90.0);
        const cad::Model blank = dovetailBlank(t, size);
        const double area = t.width * kDepth + 0.5 * kDepth * kDepth * cot;
        CHECK_THAT(blank.info().volume, WithinAbs((body + area) * size.y(), 1e-6));
        CHECK(has(planes(blank), Vec3(1, 0, 0)));
    }
    SECTION("locating slots: a half circle about each pin, open through the nearer side") {
        t.slotWidth = 8.0;
        t.slotOffsets = {-25.0, 25.0};
        t.slotAcross = {6.0, -6.0};
        const cad::Model blank = dovetailBlank(t, size);
        const double r = t.slotWidth / 2.0;
        // What a slot takes below the shoulder up to the height `s`: the half disc about its
        // pin, and from the pin out to the flank on its side, which is at
        // bottom / 2 - z * cot at the height z.
        const auto taken = [&](double across, double s) {
            return s * std::numbers::pi * r * r / 2.0 +
                   t.slotWidth * (s * (bottom / 2.0 - std::abs(across)) - cot * s * s / 2.0);
        };
        CHECK(blank.info().solids == 1);
        CHECK_THAT(blank.info().volume,
                   WithinAbs((body + tenonArea) * size.y() - 2.0 * taken(6.0, kDepth), 1e-6));
        int round = 0;
        for (int f = 1; f <= cad::subShapeCount(blank, cad::SubShapeType::Face); ++f) {
            round += cad::subShapeGeometry(blank, cad::SubShapeType::Face, f).kind ==
                             cad::SubShapeGeometry::Kind::Cylinder
                         ? 1
                         : 0;
        }
        CHECK(round == 2); // one round end each
        // The slot at -25, its pin 6 mm towards +X: open on that side, closed on the other.
        // As deep as the tenon: up to the shoulder, and no further.
        CHECK_FALSE(cad::containsPoint(blank, Vec3(7.0, -25.0, kDepth - 0.1)));
        CHECK(cad::containsPoint(blank, Vec3(7.0, -25.0, kDepth + 0.1)));
        CHECK_FALSE(cad::containsPoint(blank, Vec3(14.0, -25.0, 0.1)));
        CHECK_FALSE(cad::containsPoint(blank, Vec3(6.0 - 3.9, -25.0, 0.1)));
        CHECK(cad::containsPoint(blank, Vec3(6.0 - 4.1, -25.0, 0.1)));
        CHECK(
            cad::containsPoint(blank, Vec3(6.0 - 3.0, -25.0 + 3.0, 0.1))); // outside the round end
        CHECK(cad::containsPoint(blank, Vec3(-12.0, -25.0, 0.1)));
        CHECK(cad::containsPoint(blank, Vec3(7.0, -25.0 + 4.1, 0.1)));
        CHECK(cad::containsPoint(blank, Vec3(7.0, -25.0 - 4.1, 0.1)));
        // The one at 25, its pin towards -X, opens there.
        CHECK_FALSE(cad::containsPoint(blank, Vec3(-12.0, 25.0, 0.1)));
        CHECK(cad::containsPoint(blank, Vec3(12.0, 25.0, 0.1)));
    }
    SECTION("what cannot be made is refused, naming the value") {
        // A negative slot width is refused with no slot to use it too: the file takes none.
        t.slotWidth = -1.0;
        CHECK_THROWS_WITH(checkDovetailBlank(t, Vec3(60.0, 80.0, 25.0)),
                          ContainsSubstring("width is 0 or more"));
        t.slotWidth = 0.0;
        CHECK_THROWS_WITH(dovetailBlank(t, Vec3(35.0, 80.0, 25.0)),
                          ContainsSubstring("wider than the stock across the dovetail (35.000"));
        CHECK_THROWS_WITH(dovetailBlank(t, Vec3(60.0, 80.0, 5.0)),
                          ContainsSubstring("no taller than the tenon's depth (5.000 mm)"));
        t.slotWidth = 8.0;
        t.slotOffsets = {37.0};
        CHECK_THROWS_WITH(dovetailBlank(t, size),
                          ContainsSubstring("does not fit in the stock's length"));
        t.slotOffsets = {0.0, 6.0};
        CHECK_THROWS_WITH(dovetailBlank(t, size), ContainsSubstring("overlap"));
        // At the same place along the dovetail: apart when they open to opposite sides and
        // their round ends do not meet.
        t.slotOffsets = {0.0, 0.0};
        t.slotAcross = {-10.0, 10.0};
        CHECK_NOTHROW(checkDovetailBlank(t, size));
        CHECK_FALSE(overlappingDovetailSlots(t.slotWidth, t.slotOffsets, t.slotAcross));
        t.slotAcross = {-3.0, 3.0};
        CHECK_THROWS_WITH(dovetailBlank(t, size), ContainsSubstring("overlap"));
        // Nearer than a width along and across, but their pins a width apart: the round ends
        // do not meet.
        t.slotOffsets = {0.0, 6.0};
        t.slotAcross = {-3.0, 3.0};
        CHECK_NOTHROW(checkDovetailBlank(t, size)); // the pins 8.49 mm apart, the slots 8 wide
        CHECK_FALSE(overlappingDovetailSlots(t.slotWidth, t.slotOffsets, t.slotAcross));
        t.slotOffsets = {0.0, 5.0};
        CHECK_THROWS_WITH(dovetailBlank(t, size), ContainsSubstring("overlap")); // 7.81 apart
        t.slotOffsets = {0.0, 0.0};
        t.slotAcross = {4.0, 10.0};
        CHECK_THROWS_WITH(dovetailBlank(t, size), ContainsSubstring("overlap"));
        t.slotAcross.clear();
        {
            // A slot wider than the tenon would cut it through.
            DovetailTenon narrow = t;
            narrow.width = 10.0;
            narrow.angleA = narrow.angleB = std::numbers::pi / 2.0;
            narrow.slotWidth = 16.0;
            narrow.slotOffsets = {0.0};
            CHECK_THROWS_WITH(dovetailBlank(narrow, size),
                              ContainsSubstring("cuts through the tenon"));
            narrow.slotWidth = 6.0;
            CHECK_NOTHROW(checkDovetailBlank(narrow, size));
            narrow.slotWidth = 12.0;
            narrow.slotAcross = {2.0}; // its round end 1 mm inside the far side
            CHECK_NOTHROW(checkDovetailBlank(narrow, size));
            narrow.slotAcross = {0.5}; // and 0.5 mm past it
            CHECK_THROWS_WITH(dovetailBlank(narrow, size),
                              ContainsSubstring("cuts through the tenon"));
            // Its pin beyond the tenon, towards the side it opens to: the round end still
            // reaches through the far side.
            narrow.slotWidth = 24.0;
            narrow.slotAcross = {6.0};
            CHECK_THROWS_WITH(dovetailBlank(narrow, size),
                              ContainsSubstring("cuts through the tenon"));
            narrow.slotWidth = 6.0; // and a narrow one there is beside the tenon
            CHECK_NOTHROW(checkDovetailBlank(narrow, size));
            // Flank angles from 0.001 degrees, as the model page shows them.
            DovetailTenon flat = t;
            flat.slotOffsets.clear();
            flat.slotAcross.clear();
            flat.width = 1.0;
            flat.depth = 0.0001;
            flat.angleA = flat.angleB = 0.001 * std::numbers::pi / 180.0;
            CHECK_NOTHROW(checkDovetailBlank(flat, size));
            flat.angleA = 0.0004 * std::numbers::pi / 180.0;
            CHECK_THROWS_WITH(checkDovetailBlank(flat, Vec3(600.0, 80.0, 25.0)),
                              ContainsSubstring("from 0.001 to 90 degrees"));
        }
        // A pin so near the stock's side that the round end would cut through it.
        t.slotOffsets = {0.0};
        t.slotAcross = {-27.0};
        CHECK_THROWS_WITH(dovetailBlank(t, size),
                          ContainsSubstring("does not fit in the stock's width"));
        t.slotAcross = {1.0, 2.0};
        CHECK_THROWS_WITH(dovetailBlank(t, size), ContainsSubstring("or none"));
        t.slotAcross.clear();
        t.slotOffsets = {0.0};
        t.slotWidth = 0.0;
        CHECK_THROWS_WITH(dovetailBlank(t, size), ContainsSubstring("need a width above 0"));
    }
}

TEST_CASE("a setup's box stock prepared for its dovetail holding",
          "[document][workholding][dovetail]") {
    using namespace fixtures::dovetail;
    CancelToken cancel;
    NullProgress progress;
    WorkholdingPackage library = fixture("dovetail.ocamhold");
    {
        StockHolding& h = library.workholding.holdings.front();
        h.slotWidth = 6.0;
        h.slotOffsets = {-20.0, 20.0};
    }
    Document doc;
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(std::nullopt);
    auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(setupId);
    };
    auto change = [&](const std::function<void(Setup&)>& f) {
        ::ocam::test::edit(doc).modify("change", [&](Project& p) { f(*p.findSetup(setupId)); });
    };
    // X 0..60, Y 0..80, Z -25..0 in the project.
    change([](Setup& s) {
        s.stock.boxSize = Vec3(60.0, 80.0, 25.0);
        s.stock.prepared = true;
    });

    SECTION("without a dovetail holding the box stays, and says why") {
        auto shape = doc.stockShape(setupId);
        REQUIRE(shape);
        REQUIRE(shape->prepared);
        CHECK_THAT(shape->prepared->problem, ContainsSubstring("has no workholding"));
        CHECK_FALSE(stockMeshInWcs(doc, setup()));
        CHECK(stockMeshInWcs(doc, setup(), false));
        const WorkholdingPackage vise = fixture("vise.ocamhold");
        doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setupId);
        shape = doc.stockShape(setupId);
        REQUIRE(shape);
        REQUIRE(shape->prepared);
        CHECK_THAT(shape->prepared->problem, ContainsSubstring("is not a dovetail"));
        CHECK(setupWorkholdingPose(doc, setup())); // the vise still closes on the box
    }

    doc.useWorkholding(library, importWorkholdingBodies(library, cancel, progress), setupId);
    change([](Setup& s) {
        s.workholding->rotation = 0;
        s.workholding->shift = 0.0;
        s.workholding->jaws = JawSetting::OnStock;
    });
    const double run = kDepth * std::tan(degToRad(kFlankAngle));

    SECTION("a later setup on this stock is keyed by the fixture's slots") {
        // Stock from the prepared setup, with no workholding of its own.
        Uuid laterId;
        ::ocam::test::edit(doc).modify("later", [&](Project& p) {
            Setup later;
            later.name = "Later";
            later.stock.kind = StockKind::FromSetup;
            later.stock.sourceSetup = setupId;
            Operation op;
            op.name = "Face";
            op.type = "face";
            later.operations.push_back(op);
            laterId = later.id;
            p.setups.push_back(later);
        });
        const auto key = [&] {
            const Setup& later = *doc.project().findSetup(laterId);
            return toolpathInputKey(doc, later, later.operations.front());
        };
        const std::string before = key();
        ::ocam::test::edit(doc).modify("slots", [&](Project& p) {
            p.workholdings.front().holdings.front().slotOffsets = {-25.0, 20.0};
        });
        CHECK(key() != before);
    }

    SECTION("the tenon sits where the fixture holds it") {
        const auto shape = doc.stockShape(setupId);
        REQUIRE(shape);
        CHECK(shape->kind == StockShape::Kind::Box);
        CHECK(near(shape->box.size(), Vec3(60.0, 80.0, 25.0)));
        REQUIRE(shape->prepared);
        const PreparedStock& blank = *shape->prepared;
        CHECK(blank.problem.empty());
        CHECK(near(blank.size, Vec3(60.0, 80.0, 25.0)));
        CHECK(near(blank.origin, Vec3(30.0, 40.0, -25.0)));
        CHECK(blank.frame.isApprox(Mat3::Identity(), 1e-12));
        CHECK_THAT(blank.tenon.width, WithinAbs(kModelledWidth, 1e-6));
        CHECK_THAT(blank.tenon.depth, WithinAbs(kDepth, 1e-12));
        CHECK(blank.tenon.slotOffsets == std::vector<double>{-20.0, 20.0});

        // In the fixture's coordinates: the tenon's bottom the depth below the seat, between
        // the flanks; the blank's X from flank to flank, its Y along the dovetail.
        const auto pose = setupWorkholdingPose(doc, setup());
        REQUIRE(pose);
        const Transform3 toTemplate =
            pose->templateToWcs.inverse() * setup().wcs.toParent().inverse();
        CHECK(near(toTemplate * blank.origin, Vec3(0, 0, kSeat - kDepth)));
        CHECK(near(toTemplate.linear() * blank.frame.col(0), Vec3::UnitY()));
        CHECK(near(toTemplate.linear() * blank.frame.col(1), -Vec3::UnitX()));
        CHECK(near(toTemplate.linear() * blank.frame.col(2), Vec3::UnitZ()));

        // The mesh: the box's bounds, the shoulder at the tenon's depth, nothing at the bottom
        // beyond the tenon.
        const auto mesh = stockMeshInWcs(doc, setup());
        const auto box = stockMeshInWcs(doc, setup(), false);
        REQUIRE(mesh);
        REQUIRE(box);
        CHECK(near(mesh->bounds().min, box->bounds().min));
        CHECK(near(mesh->bounds().max, box->bounds().max));
        const Transform3 toProject = setup().wcs.toParent();
        bool shoulder = false;
        for (const Vec3& v : mesh->vertices) {
            const Vec3 q = toProject * v;
            shoulder = shoulder || (std::abs(q.z() + 20.0) < 1e-6 && std::abs(q.x()) < 1e-6);
            if (q.z() < -25.0 + 1e-6) {
                CHECK(std::abs(q.x() - 30.0) < kModelledWidth / 2.0 + run + 1e-6);
            }
        }
        CHECK(shoulder);
    }

    SECTION("turned, shifted and with a typed tenon width") {
        change([](Setup& s) {
            s.workholding->rotation = 90;
            s.workholding->shift = 5.0;
            s.workholding->jaws = JawSetting::Opening;
            s.workholding->opening = 34.0;
        });
        const auto shape = doc.stockShape(setupId);
        REQUIRE(shape);
        REQUIRE(shape->prepared);
        const PreparedStock& blank = *shape->prepared;
        CHECK(blank.problem.empty());
        // Across the dovetail is the stock's Y now.
        CHECK(near(blank.size, Vec3(80.0, 60.0, 25.0)));
        CHECK(near(blank.frame.col(0), Vec3::UnitY()));
        CHECK(near(blank.frame.col(1), -Vec3::UnitX()));
        CHECK_THAT(blank.tenon.width, WithinAbs(34.0, 1e-12));
        // The stock moved 5 along the dovetail, the pins did not.
        CHECK(blank.tenon.slotOffsets == std::vector<double>{-25.0, 15.0});
        const auto pose = setupWorkholdingPose(doc, setup());
        REQUIRE(pose);
        const Transform3 toTemplate =
            pose->templateToWcs.inverse() * setup().wcs.toParent().inverse();
        const Vec3 slot =
            toTemplate * (blank.toProject() * Vec3(0.0, blank.tenon.slotOffsets[1], 0.0));
        change([](Setup& s) { s.workholding->shift = 0.0; });
        const auto unshifted = doc.stockShape(setupId);
        const auto pose0 = setupWorkholdingPose(doc, setup());
        REQUIRE(unshifted);
        REQUIRE(unshifted->prepared);
        REQUIRE(pose0);
        const Transform3 toTemplate0 =
            pose0->templateToWcs.inverse() * setup().wcs.toParent().inverse();
        CHECK(near(toTemplate0 * (unshifted->prepared->toProject() * Vec3(0.0, 20.0, 0.0)), slot));
    }

    SECTION("a tenon that does not fit the stock") {
        change([](Setup& s) { s.stock.boxSize = Vec3(35.0, 80.0, 25.0); });
        const auto shape = doc.stockShape(setupId);
        REQUIRE(shape);
        REQUIRE(shape->prepared);
        CHECK_THAT(shape->prepared->problem,
                   ContainsSubstring("wider than the stock across the dovetail (35.000"));
        CHECK_FALSE(stockMeshInWcs(doc, setup()));
        CHECK(setupWorkholdingPose(doc, setup())); // the fixture shows where it holds
    }

    SECTION("in the file only when set") {
        Json j = toJson(doc.project());
        CHECK(j.at("setups").at(0).at("stock").at("prepared") == true);
        CHECK(projectFromJson(j).setups.front().stock.prepared);
        change([](Setup& s) { s.stock.prepared = false; });
        j = toJson(doc.project());
        CHECK_FALSE(j.at("setups").at(0).at("stock").contains("prepared"));
        const auto shape = doc.stockShape(setupId);
        REQUIRE(shape);
        CHECK_FALSE(shape->prepared);
    }
}

TEST_CASE("a dovetail blank as a model: made again, what is picked on it follows",
          "[document][workholding][dovetail]") {
    using T = cad::SubShapeType;
    const double deg = std::numbers::pi / 180.0;
    DovetailBlankSpec spec;
    spec.size = Vec3(60.0, 100.0, 40.0);
    spec.tenon.width = 30.0;
    spec.tenon.depth = 5.0;
    spec.tenon.angleA = 60.0 * deg;
    spec.tenon.angleB = 60.0 * deg;
    spec.tenon.slotWidth = 6.0;
    spec.tenon.slotOffsets = {-20.0, 20.0};
    spec.tenon.slotAcross = {8.0, 8.0};
    // Another size, tenon, angle and slots: the same faces, every one somewhere else.
    DovetailBlankSpec resized = spec;
    resized.size = Vec3(80.0, 150.0, 50.0);
    resized.tenon.width = 40.0;
    resized.tenon.depth = 8.0;
    resized.tenon.angleA = 45.0 * deg;
    resized.tenon.slotWidth = 8.0;
    resized.tenon.slotOffsets = {-30.0, 45.0};
    resized.tenon.slotAcross = {5.0, 17.0}; // the second pin now past where the first was

    Document doc;
    const Uuid id = ::ocam::test::edit(doc).addDovetailBlank("Blank", spec);
    const auto entry = [&]() -> const ModelEntry& {
        return *doc.project().findModel(id);
    };
    REQUIRE(doc.model(id));
    CHECK(entry().blank == spec);
    CHECK(entry().name == "Blank");
    CHECK(doc.model(id)->info().volume ==
          Approx(dovetailBlank(spec.tenon, spec.size).info().volume).epsilon(1e-9));
    // The face with this outward normal whose middle is nearest `at`.
    const auto faceAt = [](const cad::Model& m, const Vec3& normal, const Vec3& at) {
        int best = 0;
        double bestDistance = 1e9;
        for (int i = 1; i <= cad::subShapeCount(m, T::Face); ++i) {
            const cad::SubShapeGeometry g = cad::subShapeGeometry(m, T::Face, i);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane &&
                (g.direction - normal).norm() < 1e-6 && (g.point - at).norm() < bestDistance) {
                best = i;
                bestDistance = (g.point - at).norm();
            }
        }
        REQUIRE(best > 0);
        return best;
    };
    const cad::Model before = *doc.model(id);
    const int top = faceAt(before, Vec3::UnitZ(), Vec3(0.0, 0.0, 40.0));
    // The top of the slot at -20 (cut from below, as deep as the tenon: its solid is above it).
    const int floor = faceAt(before, -Vec3::UnitZ(), Vec3(8.0, -20.0, 5.0));
    CHECK(cad::subShapeGeometry(before, T::Face, floor).point.z() == Approx(5.0));
    CHECK(std::abs(cad::subShapeGeometry(before, T::Face, floor).point.y() + 20.0) < 4.0);

    SECTION("every face, edge and corner is found again on the resized blank") {
        const cad::Model after = dovetailBlank(resized.tenon, resized.size);
        const auto map = resizedSubShapes(before, after);
        REQUIRE(map);
        for (const T type : {T::Face, T::Edge, T::Vertex}) {
            const int n = cad::subShapeCount(before, type);
            std::set<int> to;
            for (int i = 1; i <= n; ++i) {
                to.insert(map->of(type, i));
            }
            CHECK(static_cast<int>(to.size()) == n); // one to one
            CHECK(*to.begin() == 1);
            CHECK(*to.rbegin() == n);
        }
        const cad::SubShapeGeometry topNow =
            cad::subShapeGeometry(after, T::Face, map->of(T::Face, top));
        CHECK(near(topNow.direction, Vec3::UnitZ()));
        CHECK(topNow.point.z() == Approx(50.0));
        const cad::SubShapeGeometry floorNow =
            cad::subShapeGeometry(after, T::Face, map->of(T::Face, floor));
        CHECK(near(floorNow.direction, -Vec3::UnitZ()));
        CHECK(floorNow.point.y() == Approx(-30.0));
        CHECK(floorNow.point.z() == Approx(8.0));
        // Every other face keeps its normal (a round end its axis); only the flank whose angle
        // changed turns.
        int turned = 0;
        for (int i = 1; i <= cad::subShapeCount(before, T::Face); ++i) {
            const cad::SubShapeGeometry from = cad::subShapeGeometry(before, T::Face, i);
            const cad::SubShapeGeometry to =
                cad::subShapeGeometry(after, T::Face, map->of(T::Face, i));
            CHECK(from.kind == to.kind);
            const Vec3 was = from.direction;
            const Vec3 now = to.direction;
            if ((was - now).norm() > 1e-6 && (was + now).norm() > 1e-6) {
                ++turned;
                CHECK(was.x() < 0.0); // flank A, at -X
                CHECK(now.x() < 0.0);
            }
        }
        CHECK(turned > 0);
    }
    SECTION("no match across another number of slots, or a step that closes up") {
        DovetailBlankSpec other = spec;
        other.tenon.slotOffsets = {20.0};
        other.tenon.slotAcross = {8.0};
        CHECK_FALSE(resizedSubShapes(before, dovetailBlank(other.tenon, other.size)));
        // A flank made straight is still the same faces.
        other = spec;
        other.tenon.angleB = 90.0 * deg;
        CHECK(resizedSubShapes(before, dovetailBlank(other.tenon, other.size)));
        // A straight tenon as wide as the stock: the shoulders close up.
        other.tenon.angleA = 90.0 * deg;
        other.tenon.width = 60.0;
        CHECK_FALSE(resizedSubShapes(before, dovetailBlank(other.tenon, other.size)));
        CHECK_FALSE(resizedSubShapes(before, cad::Model()));
    }

    // An operation with the top, the slot's floor, one of its edges and a corner picked.
    const auto pick = [&](T type, int index) {
        ShapeRef r;
        r.modelId = id;
        r.type = type;
        r.index = index;
        r.signature = cad::signatureOf(before, type, index);
        return r;
    };
    const int floorEdge = cad::faceEdges(before, floor).front();
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(id);
    ::ocam::test::edit(doc).modify("pick", [&](Project& p) {
        Operation op;
        op.name = "Slot";
        op.type = "pocket2d";
        op.geometry = {pick(T::Face, top), pick(T::Face, floor), pick(T::Edge, floorEdge)};
        op.startPoint = pick(T::Vertex, 1);
        p.findSetup(setupId)->operations.push_back(op);
        Sketch onTop; // a sketch made on the blank's top
        onTop.name = "On top";
        onTop.faceModel = id;
        onTop.faceIndex = top;
        onTop.faceSignature = cad::signatureOf(before, T::Face, top);
        p.sketches.push_back(onTop);
    });
    const auto op = [&]() -> const Operation& {
        return doc.project().findSetup(setupId)->operations.front();
    };

    SECTION("a resized blank keeps every pick, on the same face") {
        const std::string sha = entry().sha256;
        const ModelReplacement r = ::ocam::test::edit(doc).setDovetailBlank(id, resized);
        CHECK(r.broken.empty());
        CHECK(r.kept + static_cast<int>(r.moved.size()) == 5); // the sketch's face too
        CHECK(entry().blank == resized);
        CHECK(entry().sha256 != sha);
        const cad::Model& now = *doc.model(id);
        CHECK(now.info().bounds.max.z() == Approx(50.0));
        for (const ShapeRef& g : op().geometry) {
            // Each pick has the signature of the face it is on now: found by it, at its index.
            CHECK(g.signature == cad::signatureOf(now, g.type, g.index));
        }
        CHECK(near(op().geometry[0].signature.centroid, Vec3(0.0, 0.0, 50.0)));
        // The sketch is on the top where it is now.
        const Sketch& sketch = doc.project().sketches.front();
        CHECK(sketch.faceIndex == op().geometry[0].index);
        CHECK(sketch.faceSignature == op().geometry[0].signature);
        CHECK(op().geometry[1].signature.centroid.y() == Approx(-30.0));
        CHECK(op().geometry[1].signature.centroid.z() == Approx(8.0));
        // The edge is still one of the floor's.
        const std::vector<int> around = cad::faceEdges(now, op().geometry[1].index);
        CHECK(std::find(around.begin(), around.end(), op().geometry[2].index) != around.end());
        REQUIRE(op().startPoint);
        CHECK(op().startPoint->signature ==
              cad::signatureOf(now, T::Vertex, op().startPoint->index));
        // The same values again: nothing to do, nothing to undo.
        const std::string label = doc.undoLabel();
        (void)::ocam::test::edit(doc).setDovetailBlank(id, resized);
        CHECK(doc.undoLabel() == label);
        // One undo step: the blank and its picks as they were.
        doc.undo();
        CHECK(entry().blank == spec);
        CHECK(entry().sha256 == sha);
        CHECK(op().geometry[1] == pick(T::Face, floor));
        doc.redo();
        CHECK(entry().blank == resized);
        CHECK(doc.model(id)->info().bounds.max.z() == Approx(50.0));
    }
    SECTION("with a slot less, what is still there is found and the rest is reported") {
        DovetailBlankSpec fewer = spec;
        fewer.tenon.slotOffsets = {20.0};
        fewer.tenon.slotAcross = {8.0};
        const ModelReplacement r = ::ocam::test::edit(doc).setDovetailBlank(id, fewer);
        // The top is where it was; the floor of the slot at -20, its edge and perhaps the corner
        // are gone.
        CHECK(r.broken.size() >= 2);
        const cad::Model& now = *doc.model(id);
        const auto at =
            cad::matchSubShape(now, T::Face, op().geometry[0].signature, op().geometry[0].index);
        REQUIRE(at);
        CHECK(*at == op().geometry[0].index);
        CHECK_FALSE(
            cad::matchSubShape(now, T::Face, op().geometry[1].signature, op().geometry[1].index));
    }
    SECTION("a dovetail cutter of another angle than the flanks is told") {
        tooling::Tool cutter;
        cutter.number = 7;
        cutter.type = tooling::ToolType::Dovetail;
        cutter.mill.taperAngle = 30.0 * deg; // a 60 degree cutter
        tooling::Tool endMill;
        ::ocam::test::edit(doc).modify("tools", [&](Project& p) {
            p.tools.tools.push_back(cutter);
            p.tools.tools.push_back(endMill);
            p.findSetup(setupId)->operations.front().toolId = cutter.id;
        });
        const auto warnings = [&] {
            return dovetailCutterWarnings(doc.project(), *doc.project().findSetup(setupId), op());
        };
        CHECK(warnings().empty()); // 60 degree flanks
        DovetailBlankSpec other = spec;
        other.tenon.angleA = 45.0 * deg;
        (void)::ocam::test::edit(doc).setDovetailBlank(id, other);
        CHECK(warnings().empty()); // flank B is still its angle
        other.tenon.angleB = 45.0 * deg;
        (void)::ocam::test::edit(doc).setDovetailBlank(id, other);
        REQUIRE(warnings().size() == 1);
        CHECK_THAT(warnings().front(), ContainsSubstring("T7 is a 60 degree dovetail cutter"));
        CHECK_THAT(warnings().front(), ContainsSubstring("'Blank' are at 45 and 45 degrees"));
        // Any other tool is not a dovetail cutter's business.
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) {
            p.findSetup(setupId)->operations.front().toolId = endMill.id;
        });
        CHECK(warnings().empty());
    }
    SECTION("values that make no blank change nothing") {
        DovetailBlankSpec bad = spec;
        bad.tenon.width = 70.0;
        const std::string label = doc.undoLabel();
        CHECK_THROWS_WITH(::ocam::test::edit(doc).setDovetailBlank(id, bad),
                          ContainsSubstring("wider than the stock"));
        CHECK(entry().blank == spec);
        CHECK(doc.undoLabel() == label);
        CHECK_THROWS_WITH(::ocam::test::edit(doc).setDovetailBlank(Uuid::generate(), spec),
                          ContainsSubstring("no such model"));
    }
    SECTION("in the file: the values with the model, read back") {
        const Json j = toJson(doc.project());
        const Json& blank = j.at("models").at(0).at("dovetail_blank");
        CHECK(blank.at("angle_a_deg").get<double>() == Approx(60.0));
        CHECK(blank.at("slot_offsets").size() == 2);
        CHECK(projectFromJson(j).models.front().blank == entry().blank);
        DovetailBlankSpec plain = spec;
        plain.tenon.slotOffsets.clear();
        plain.tenon.slotAcross.clear();
        plain.tenon.slotWidth = 0.0;
        (void)::ocam::test::edit(doc).setDovetailBlank(id, plain);
        const Json bare = toJson(doc.project()).at("models").at(0).at("dovetail_blank");
        CHECK_FALSE(bare.contains("slot_offsets"));
        CHECK_FALSE(bare.contains("slot_width"));
        CHECK(projectFromJson(toJson(doc.project())).models.front().blank == plain);
        // The slots' size without slots is kept: it is there when a slot is added again.
        plain.tenon.slotWidth = 6.0;
        (void)::ocam::test::edit(doc).setDovetailBlank(id, plain);
        CHECK(projectFromJson(toJson(doc.project())).models.front().blank == plain);
    }
}

TEST_CASE("the dovetail blank's commands", "[document][workholding][dovetail][commands]") {
    namespace cmd = ocam::document::commands;
    using namespace fixtures::dovetail;
    Document doc;
    const Json values{{"size", {60.0, 100.0, 40.0}}, {"tenon_width", 30.0},
                      {"tenon_depth", 5.0},          {"angle_a_deg", 60.0},
                      {"slot_width", 6.0},           {"slot_offsets", {-20.0, 20.0}}};
    const Json added = cmd::run(doc, "model.add_dovetail_blank", values);
    CHECK(added.at("name") == "Dovetail blank");
    CHECK(added.at("dovetail_blank").at("angle_b_deg").get<double>() == Approx(60.0)); // as A
    CHECK(added.at("bounds").at("max")[2].get<double>() == Approx(40.0));
    CHECK(added.at("bounds").at("min")[0].get<double>() == Approx(-30.0));

    SECTION("resized: a new revision, the values not given kept") {
        const Json r = cmd::run(doc, "model.set_dovetail_blank",
                                Json{{"model", added.at("id")}, {"size", {60.0, 120.0, 45.0}}});
        CHECK(r.at("revision") != r.at("previous_revision"));
        CHECK(r.at("broken").empty());
        CHECK(r.at("bounds").at("max")[2].get<double>() == Approx(45.0));
        CHECK(r.at("dovetail_blank").at("tenon_width").get<double>() == Approx(30.0));
        CHECK(r.at("dovetail_blank").at("slot_offsets").size() == 2);
    }
    SECTION("a flank a hair over 90 degrees is kept as 90, which the file takes") {
        const Json r = cmd::run(doc, "model.set_dovetail_blank",
                                Json{{"model", added.at("id")}, {"angle_a_deg", 90.0 + 1e-8}});
        CHECK(r.at("dovetail_blank").at("angle_a_deg").get<double>() <= 90.0);
        REQUIRE(doc.project().models.front().blank);
        CHECK(doc.project().models.front().blank->tenon.angleA <= std::numbers::pi / 2.0);
    }
    SECTION("straight flanks, and a hair over: saved, the project opens again") {
        Json straight = values;
        straight["tenon_width"] = 60.0;
        straight["angle_a_deg"] = 90.0;
        straight["angle_b_deg"] = 90.0 + 1e-8;
        (void)cmd::run(doc, "model.add_dovetail_blank", straight);
        const auto ocam = std::filesystem::temp_directory_path() / "oxcam-straight-blank.ocam";
        doc.save(ocam);
        const Document opened = Document::open(ocam);
        std::filesystem::remove(ocam);
        REQUIRE(opened.project().models.size() == 2);
        REQUIRE(opened.project().models.back().blank);
        CHECK(opened.project().models.back().blank->tenon.angleA == Approx(std::numbers::pi / 2.0));
        CHECK(opened.project().models.back().blank->tenon.angleB <= std::numbers::pi / 2.0);
        CHECK(opened.project() == doc.project());
    }
    SECTION("refused: positions across that are not one per slot, zeros too") {
        CHECK_THROWS(cmd::run(doc, "model.set_dovetail_blank",
                              Json{{"model", added.at("id")},
                                   {"slot_offsets", {-20.0, 20.0}},
                                   {"slot_across", {0.0}}}));
        CHECK_NOTHROW(cmd::run(doc, "model.set_dovetail_blank",
                               Json{{"model", added.at("id")},
                                    {"slot_offsets", {-20.0, 20.0}},
                                    {"slot_across", {0.0, 0.0}}}));
    }
    SECTION("refused: values missing, values that make no blank") {
        Json missing = values;
        missing.erase("tenon_depth");
        CHECK_THROWS_WITH(cmd::run(doc, "model.add_dovetail_blank", missing),
                          ContainsSubstring("tenon_depth is required"));
        CHECK_THROWS_WITH(cmd::run(doc, "model.set_dovetail_blank",
                                   Json{{"model", added.at("id")}, {"tenon_width", 80.0}}),
                          ContainsSubstring("wider than the stock"));
        CHECK(doc.project().models.size() == 1);
    }
    SECTION("from a setup's prepared stock: its values, where the stock is") {
        CancelToken cancel;
        NullProgress progress;
        const WorkholdingPackage library = fixture("dovetail.ocamhold");
        const Uuid setupId = ::ocam::test::edit(doc).addSetup(std::nullopt);
        ::ocam::test::edit(doc).modify("stock", [&](Project& p) {
            p.findSetup(setupId)->stock.boxSize = Vec3(60.0, 80.0, 25.0);
        });
        // Not prepared yet.
        CHECK_THROWS_WITH(
            cmd::run(doc, "model.add_dovetail_blank", Json{{"setup", setupId.toString()}}),
            ContainsSubstring("is not prepared"));
        doc.useWorkholding(library, importWorkholdingBodies(library, cancel, progress), setupId);
        ::ocam::test::edit(doc).modify(
            "prepared", [&](Project& p) { p.findSetup(setupId)->stock.prepared = true; });
        const auto stock = doc.stockShape(setupId);
        REQUIRE(stock);
        REQUIRE(stock->prepared);
        REQUIRE(stock->prepared->problem.empty());
        const Json made = cmd::run(doc, "model.add_dovetail_blank",
                                   Json{{"setup", setupId.toString()}, {"name", "Prep"}});
        const ModelEntry& entry = doc.project().models.back();
        CHECK(entry.name == "Prep");
        REQUIRE(entry.blank);
        CHECK(entry.blank->tenon == stock->prepared->tenon);
        CHECK(near(entry.blank->size, stock->prepared->size));
        // The model is where the stock is: the same box in the project.
        const auto bounds = doc.modelBounds(entry.id);
        REQUIRE(bounds);
        const geom3d::Aabb3 box = stock->bounds();
        CHECK(near(bounds->min, box.min));
        CHECK(near(bounds->max, box.max));
        CHECK(made.at("dovetail_blank").at("tenon_depth").get<double>() ==
              Approx(stock->prepared->tenon.depth));
    }
}

TEST_CASE("a custom fixture seats the stock's chosen point", "[document][workholding]") {
    using namespace fixtures::plate;
    const WorkholdingTemplate w = fixture("plate.ocamhold").workholding;
    CHECK(w.validate().empty());
    SetupWorkholding placement;
    placement.templateId = w.id;
    const geom3d::Aabb3 stock{Vec3(0, 0, -20), Vec3(60, 40, 0)};
    WorkholdingPose pose = poseWorkholding(w, placement, stock);
    // The stock's bottom centre on the plate's top centre, its X along the plate's front edge.
    CHECK(near(pose.templateToWcs.inverse() * Vec3(30, 20, -20),
               Vec3(kLength / 2, kWidth / 2, kThickness)));
    CHECK_THAT(std::abs((pose.templateToWcs.linear() * Vec3::UnitX()).x()), WithinAbs(1.0, 1e-9));
    CHECK(near(pose.mount, pose.templateToWcs * Vec3::Zero()));

    // Another point of the stock: its min corner.
    WorkholdingTemplate corner = w;
    corner.holdings[0].anchor = {0, 0, 0};
    pose = poseWorkholding(corner, placement, stock);
    CHECK(near(pose.templateToWcs.inverse() * Vec3(0, 0, -20),
               Vec3(kLength / 2, kWidth / 2, kThickness)));
}

TEST_CASE("setups with a workholding: validation and project round-trip",
          "[document][workholding][io]") {
    Project p = testing::sampleProject();
    const WorkholdingTemplate w = workholdingFromJson(v1Vise(), "vise");
    p.workholdings.push_back(w);
    SetupWorkholding placement;
    placement.templateId = w.id;
    placement.holding = "Jaws";
    placement.jaws = JawSetting::Opening;
    placement.opening = 70.0;
    placement.rotation = 270;
    placement.shift = -2.5;
    placement.travel = {{"Moving jaw", 3.0}};
    p.setups[0].workholding = placement;
    SetupPlacement onMachine;
    onMachine.target = Vec3(1, 2, 3);
    onMachine.mountPoint = MountPoint::WorkholdingDatum;
    p.setups[0].placement = onMachine;
    CHECK(p.validate().empty());
    CHECK(hasFixtures(p.setups[0]));
    CHECK_FALSE(hasFixtures(p.setups[1]));

    const Json doc = toJson(p);
    projectSchema().validate(doc, "project");
    CHECK_FALSE(doc.at("setups").at(0).at("workholding").contains("grip_depth"));
    CHECK_FALSE(doc.at("setups").at(0).at("workholding").contains("up")); // +Z, as before
    const Project back = projectFromJson(doc);
    CHECK(back == p);
    CHECK(dumpJson(toJson(back)) == dumpJson(doc));
    // On a 4th axis's faceplate (DL-0100): its up along WCS -X.
    Project sideways = p;
    sideways.setups[0].workholding->up = -Vec3::UnitX();
    CHECK(sideways.validate().empty());
    const Json sidewaysDoc = toJson(sideways);
    projectSchema().validate(sidewaysDoc, "project");
    CHECK(sidewaysDoc.at("setups").at(0).at("workholding").at("up") == "-x");
    CHECK(projectFromJson(sidewaysDoc) == sideways);

    // Files without workholding stay as they were.
    const Json plain = toJson(testing::sampleProject());
    CHECK_FALSE(plain.contains("workholdings"));
    CHECK_FALSE(plain.at("setups").at(0).contains("workholding"));

    Project bad = p;
    bad.setups[0].workholding->holding = "Second station";
    CHECK_THAT(bad.validate().front(), ContainsSubstring("no holding"));
    bad = p;
    bad.setups[0].workholding->travel = {{"Clamp", 1.0}};
    CHECK_THAT(bad.validate().front(), ContainsSubstring("no member 'Clamp'"));
    bad = p;
    bad.setups[0].workholding->rotation = 45;
    CHECK_THAT(bad.validate().front(), ContainsSubstring("90"));
    bad = p;
    bad.setups[0].workholding->up = Vec3(1, 0, 1).normalized();
    CHECK_THAT(bad.validate().front(), ContainsSubstring("along a WCS axis"));
    bad = p;
    bad.workholdings.clear();
    CHECK_THAT(bad.validate().front(), ContainsSubstring("missing template"));

    Json badDoc = doc;
    badDoc["setups"][0]["workholding"]["rotation"] = 45;
    CHECK_THROWS_AS(projectFromJson(badDoc), Error);
    badDoc = doc;
    badDoc["setups"][0]["workholding"]["up"] = "x";
    CHECK_THROWS_AS(projectFromJson(badDoc), Error);

    removeUnusedWorkholdings(p);
    CHECK(p.workholdings.size() == 1);
    p.setups[0].workholding.reset();
    removeUnusedWorkholdings(p);
    CHECK(p.workholdings.empty());
}

TEST_CASE("the vise template holds the stock and keeps toolpaths clear",
          "[document][workholding][generate]") {
    using namespace fixtures;
    CancelToken cancel;
    NullProgress progress;
    const WorkholdingPackage library = fixture("vise.ocamhold");

    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(model);
    tooling::Tool mill = testing::withPreset(tooling::makeFlatEndMill(1, 10.0, 35.0, 72.0));
    ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(mill); });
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
    ::ocam::test::edit(doc).modify(
        "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(profile); });
    auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(setupId);
    };
    auto key = [&] {
        return toolpathInputKey(doc, setup(), setup().operations.front());
    };
    auto generate = [&] {
        return generateToolpath(doc, setup(), setup().operations.front(), cancel, progress);
    };
    const toolpath::Toolpath free = generate();
    CHECK(free.warnings.empty());
    const std::string k0 = key();

    doc.useWorkholding(library, importWorkholdingBodies(library, cancel, progress), setupId);
    REQUIRE(setup().workholding);
    ::ocam::test::edit(doc).modify("place", [&](Project& p) {
        p.findSetup(setupId)->workholding->rotation = 90;
        p.findSetup(setupId)->workholding->gripDepth = vise::kGripDepth;
    });
    CHECK(doc.project().validate().empty());
    const std::string k1 = key();
    CHECK(k1 != k0);

    const auto bodies = fixtureBodiesInWcs(doc, setup());
    REQUIRE(bodies.size() == 3);
    geom3d::Aabb3 jawBox;
    for (const auto& b : bodies) {
        if (b.name == "Fixed jaw") {
            jawBox = b.mesh.bounds();
        }
    }
    CHECK_THAT(jawBox.max.y(), WithinAbs(0.0, 1e-6));
    CHECK_THAT(jawBox.max.z(), WithinAbs(-31.0 + vise::kGripDepth, 1e-6));
    CHECK_THAT(jawBox.min.x(), WithinAbs(1.0, 1e-6)); // 100 wide jaws on the 102 long stock

    // The profile is trimmed where it would run into the jaws: wherever the 10 mm cutter is over
    // a jaw, its tip stays the clearance above it; the ends are still cut to depth.
    const toolpath::Toolpath held = generate();
    CHECK(std::none_of(held.warnings.begin(), held.warnings.end(), [](const std::string& w) {
        return w.find("trimmed") != std::string::npos; // no warning under Avoid / trim (#176)
    }));
    const double jawTop = -31.0 + vise::kGripDepth;
    bool cutBelowTops = false;
    for (const auto& run : toolpath::sampleRuns(held, 0.01)) {
        for (const Vec3& q : run.points) {
            const double dx = std::max({1.0 - q.x(), q.x() - 101.0, 0.0});
            const double dy = std::max({q.y() - 0.0, 0.0});
            const double dyMoving = std::max({62.0 - q.y(), 0.0});
            if (std::min(std::hypot(dx, dy), std::hypot(dx, dyMoving)) < 5.0) {
                CHECK(q.z() >= jawTop + 1.0 - 1e-3);
            }
            cutBelowTops =
                cutBelowTops || (q.z() < jawTop && run.feedClass == toolpath::FeedClass::Cut);
        }
    }
    CHECK(cutBelowTops);

    // Collision detection (DL-0114). The default is Avoid / trim, as set.
    const auto collisions = [&](const char* mode) {
        ::ocam::test::edit(doc).modify("mode", [&](Project& p) {
            p.findSetup(setupId)->operations.front().parameters["collision_detection"] = mode;
        });
    };
    collisions("avoid");
    CHECK(generate().moves == held.moves);
    // Fail: refused in one short line, naming the workholding and the move.
    collisions("fail");
    CHECK_THROWS_WITH(generate(), ContainsSubstring(" the workholding at move "));
    // Disabled: the toolpath as without the vise, nothing said.
    collisions("disabled");
    const toolpath::Toolpath unchecked = generate();
    CHECK(unchecked.moves == free.moves);
    CHECK(unchecked.fixtureHits.empty());
    CHECK(std::none_of(unchecked.warnings.begin(), unchecked.warnings.end(),
                       [](const std::string& w) { return w.find("workholding") != w.npos; }));
    ::ocam::test::edit(doc).modify("default", [&](Project& p) {
        p.findSetup(setupId)->operations.front().parameters.erase("collision_detection");
    });
    CHECK(generate().moves == held.moves);

    // A part that does not collide is left out of the clearance.
    ::ocam::test::edit(doc).modify("no collide", [&](Project& p) {
        for (auto& w : p.workholdings) {
            for (auto& part : w.parts) {
                part.collides = part.name != "Moving jaw";
            }
        }
    });
    CHECK(fixtureBodiesInWcs(doc, setup()).size() == 2);
    CHECK(key() != k1);
    doc.undo();

    // The simulation includes the vise: the trimmed toolpath is clear, the free one hits it.
    SimulationOptions options;
    options.compare = false;
    options.resolution = 1.0;
    const SetupSimulation clear = simulateSetup(doc, setupId, options, cancel, progress);
    CHECK(clear.fixtureCollisionCount() == 0);
    CHECK_FALSE(clear.hasErrors());
    options.toolpathFor = [&](const Operation&) {
        return std::optional(free);
    };
    const SetupSimulation crash = simulateSetup(doc, setupId, options, cancel, progress);
    REQUIRE(crash.fixtureCollisionCount() > 0);
    const auto& c = crash.operations.front().fixtureCollisions.front();
    CHECK((c.body == "Fixed jaw" || c.body == "Moving jaw"));

    // A typed opening out of range: generation refuses, naming the range.
    ::ocam::test::edit(doc).modify("open", [&](Project& p) {
        p.findSetup(setupId)->workholding->jaws = JawSetting::Opening;
        p.findSetup(setupId)->workholding->opening = 200.0;
    });
    CHECK_THROWS_WITH(generate(), ContainsSubstring("the jaws can't reach 200.000 mm"));

    // Saved and opened again: the parts travel in the project.
    ::ocam::test::edit(doc).modify(
        "open", [&](Project& p) { p.findSetup(setupId)->workholding->opening = 80.0; });
    const auto ocam = std::filesystem::temp_directory_path() / "oxcam_test_vise.ocam";
    doc.save(ocam);
    const Document opened = Document::open(ocam);
    std::filesystem::remove(ocam);
    CHECK(opened.project() == doc.project());
    CHECK(fixtureBodiesInWcs(opened, *opened.project().findSetup(setupId)).size() == 3);
    CHECK(opened.workholdingPackage(library.workholding.id)->files == library.files);

    // Undo takes the vise off again and drops the template.
    while (doc.project().findSetup(setupId)->workholding) {
        doc.undo();
    }
    CHECK(doc.project().workholdings.empty());
    CHECK(key() == k0);
}

TEST_CASE("3D roughing in a vise is planned around the jaws (#174)",
          "[document][workholding][generate][zlevel]") {
    // The block in the test vise with 16 mm of stock on every side: the jaws close on the stock,
    // so below their tops the roughing cannot clear the stock beside them. On main the trim
    // plunged back on to the passes from the retract height; now each level is planned around
    // the jaws, entered by its helix and leads, and nothing is left to trim.
    using namespace fixtures;
    CancelToken cancel;
    NullProgress progress;
    const WorkholdingPackage library = fixture("vise.ocamhold");
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(model);
    tooling::Tool mill = testing::withPreset(tooling::makeFlatEndMill(1, 10.0, 22.0, 72.0));
    ::ocam::test::edit(doc).modify("tool", [&](Project& p) {
        p.tools.tools.push_back(mill);
        p.findSetup(setupId)->stock.offsetSide = 16.0;
    });
    Operation rough;
    rough.name = "Rough";
    rough.type = "zlevel_rough";
    rough.toolId = mill.id;
    rough.presetId = mill.presets.front().id;
    rough.presetOverrides = testing::stepDown(6.0);
    ::ocam::test::edit(doc).modify(
        "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(rough); });
    doc.useWorkholding(library, importWorkholdingBodies(library, cancel, progress), setupId);
    ::ocam::test::edit(doc).modify("place", [&](Project& p) {
        p.findSetup(setupId)->workholding->rotation = 90;
        p.findSetup(setupId)->workholding->gripDepth = vise::kGripDepth;
    });
    REQUIRE(doc.project().validate().empty());
    auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(setupId);
    };
    auto generate = [&] {
        return generateToolpath(doc, setup(), setup().operations.front(), cancel, progress);
    };
    const auto collisions = [&](const char* mode) {
        ::ocam::test::edit(doc).modify("mode", [&](Project& p) {
            p.findSetup(setupId)->operations.front().parameters["collision_detection"] = mode;
        });
    };
    const OperationHeightValues hv = operationHeights(doc, setup(), setup().operations.front());
    const double retract = hv.retract;
    REQUIRE(hv.top);
    std::vector<geom3d::Aabb3> jaws;
    for (const auto& b : fixtureBodiesInWcs(doc, setup())) {
        if (b.name == "Fixed jaw" || b.name == "Moving jaw") {
            jaws.push_back(b.mesh.bounds());
        }
    }
    REQUIRE(jaws.size() == 2);
    const double jawTop = jaws.front().max.z();
    // How near the tool's tip comes to a jaw while below its top plus the clearance, as the
    // cutter's 5 mm radius and the 1 mm clearance must keep it: 6 mm in XY.
    const auto nearest = [&](const toolpath::Toolpath& tp) {
        double d = std::numeric_limits<double>::infinity();
        for (const auto& run : toolpath::sampleRuns(tp, 0.01)) {
            for (const Vec3& q : run.points) {
                for (const geom3d::Aabb3& j : jaws) {
                    if (q.z() < j.max.z() + 1.0 - 1e-3) {
                        const double dx = std::max({j.min.x() - q.x(), 0.0, q.x() - j.max.x()});
                        const double dy = std::max({j.min.y() - q.y(), 0.0, q.y() - j.max.y()});
                        d = std::min(d, std::hypot(dx, dy));
                    }
                }
            }
        }
        return d;
    };

    // Disabled: the passes run into the jaws below their tops.
    collisions("disabled");
    const toolpath::Toolpath unchecked = generate();
    CHECK(nearest(unchecked) < 5.0);
    // Fail refuses it as before (DL-0114).
    collisions("fail");
    CHECK_THROWS_WITH(generate(), ContainsSubstring(" the workholding at move "));

    // Avoid / trim: planned around them, without a warning (#176).
    collisions("avoid");
    const toolpath::Toolpath tp = generate();
    CHECK(std::none_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
        return w.find("trimmed") != std::string::npos;
    }));
    CHECK(nearest(tp) >= 6.0 - 1e-3);
    Vec3 from = tp.start;
    bool cutBesideJaws = false;
    for (std::size_t i = 0; i < tp.moves.size(); ++i) {
        const toolpath::Move& m = tp.moves[i];
        INFO("move " << i);
        const bool fed = m.kind == toolpath::MoveKind::Linear || m.isArc();
        // No feed comes down from the retract height into the material, and no plunge from up
        // there goes straight on to a cut (the strategy's own plunges come just above the
        // level, in air).
        CHECK_FALSE((fed && from.z() >= retract - 1e-6 && m.end.z() < *hv.top - 1e-6));
        if (m.feedClass == toolpath::FeedClass::Plunge && i + 1 < tp.moves.size() &&
            tp.moves[i + 1].feedClass == toolpath::FeedClass::Cut) {
            CHECK(from.z() < retract - 1e-6);
        }
        // The passes go round the jaws' reach below their tops: along the jaws, 6 mm off.
        for (const geom3d::Aabb3& j : jaws) {
            const double dy = std::max({j.min.y() - m.end.y(), 0.0, m.end.y() - j.max.y()});
            cutBesideJaws = cutBesideJaws ||
                            (m.feedClass == toolpath::FeedClass::Cut && m.end.z() < jawTop - 1.0 &&
                             dy < 12.0 && m.end.x() > j.min.x() && m.end.x() < j.max.x());
        }
        from = m.end;
    }
    CHECK(cutBesideJaws);
}

TEST_CASE("the fixture project with a vise template generates", "[document][workholding]") {
    const Document doc = Document::open(kFixtures / "vise_project.ocam");
    REQUIRE(doc.project().workholdings.size() == 1);
    const Setup& setup = doc.project().setups.front();
    REQUIRE(setup.workholding);
    CancelToken cancel;
    NullProgress progress;
    for (const Operation& op : setup.operations) {
        CHECK_NOTHROW(generateToolpath(doc, setup, op, cancel, progress));
    }
}

namespace {

/// A workholding's parts from one of the fixtures' multi-body STEP files, every body a part,
/// with their models read back from their files (as the editor has them).
struct Imported {
    WorkholdingPackage package;
    std::map<std::string, cad::Model> models;
    const cad::Model* modelOf(const WorkholdingPart& p) const {
        const auto it = models.find(p.sha256);
        return it == models.end() ? nullptr : &it->second;
    }
    /// The first face of part `index` whose exact geometry satisfies `wanted`.
    WorkholdingPick face(std::size_t index,
                         const std::function<bool(const cad::DatumGeometry&)>& wanted) const {
        const WorkholdingPart& part = package.workholding.parts.at(index);
        const cad::Model& m = *modelOf(part);
        for (int f = 1; f <= cad::subShapeCount(m, cad::SubShapeType::Face); ++f) {
            if (wanted(cad::datumGeometry(m, cad::SubShapeType::Face, f))) {
                return {part.id, cad::SubShapeType::Face, f, std::nullopt};
            }
        }
        FAIL("no such face");
        return {};
    }
    Uuid id(std::size_t index) const { return package.workholding.parts.at(index).id; }
    PartModelFn modelFn() const {
        return [this](const WorkholdingPart& p) {
            return modelOf(p);
        };
    }
};

Imported importParts(const std::filesystem::path& file) {
    CancelToken cancel;
    NullProgress progress;
    Imported out;
    for (const auto& b : cad::importStepAssembly(kFixtures / file, cancel, progress)) {
        const WorkholdingPart part = addWorkholdingPart(out.package, b.name, b.model);
        out.models.emplace(part.sha256,
                           cad::Model::importStepData(out.package.files.at(part.sha256), b.name,
                                                      cancel, progress));
    }
    return out;
}

std::function<bool(const cad::DatumGeometry&)> plane(const Vec3& normal) {
    return [normal](const cad::DatumGeometry& g) {
        return g.shape == cad::DatumGeometry::Shape::Plane && g.direction.isApprox(normal, 1e-6);
    };
}

std::function<bool(const cad::DatumGeometry&)> leaning(double y) {
    return [y](const cad::DatumGeometry& g) {
        return g.shape == cad::DatumGeometry::Shape::Plane && std::abs(g.direction.z()) > 0.2 &&
               g.direction.y() * y > 0.5;
    };
}

} // namespace

TEST_CASE("a workholding imports from a STEP file coloured in its assembly (#555)",
          "[document][workholding]") {
    const ::ocam::test::TemporaryStep file(
        "oxcam_coloured_vise.step",
        ::ocam::test::colouredInAssembly(kFixtures / "vise_assembly.step").text);
    const Imported in = importParts(file.path());
    REQUIRE(in.package.workholding.parts.size() == 3);
    for (const WorkholdingPart& part : in.package.workholding.parts) {
        REQUIRE(in.modelOf(part));
        CHECK(in.modelOf(part)->info().solids == 1);
    }
}

TEST_CASE("the setup wizard's answers make a standard vise", "[document][workholding][wizard]") {
    using namespace fixtures::vise;
    const Imported in = importParts("vise_assembly.step");
    WorkholdingAnswers a;
    a.type = FixtureType::Vise;
    a.name = "Wizard vise";
    CHECK(missingAnswers(a).size() == 4);
    CHECK_THROWS_WITH(buildWorkholding(a, in.package.workholding.parts, in.modelFn()),
                      ContainsSubstring("moving jaw"));
    a.moving = {in.id(2)};
    a.faceA = in.face(1, plane(Vec3::UnitY()));  // the fixed jaw's face towards the gap
    a.faceB = in.face(2, plane(-Vec3::UnitY())); // the moving jaw's face towards the gap
    a.top = in.face(1, plane(Vec3::UnitZ()));
    a.minOpening = 0.0;
    a.maxOpening = kMaxOpening;
    a.gripDepth = kGripDepth;
    REQUIRE(missingAnswers(a).empty());
    const WorkholdingTemplate w = buildWorkholding(a, in.package.workholding.parts, in.modelFn());
    CHECK(w.validate().empty());
    CHECK(w.up.isApprox(Vec3::UnitZ()));
    REQUIRE(w.members.size() == 1);
    CHECK(w.members[0].direction.isApprox(Vec3::UnitY()));
    CHECK(w.parts[2].member == "Moving jaw");
    CHECK(w.parts[1].member.empty());
    const StockHolding& h = w.holdings.front();
    // The opening as modelled, its range, and a slider position.
    CHECK_THAT(holdingOpening(w, h, {}), WithinAbs(kModelledOpening, 1e-6));
    const auto range = openingRange(w, h);
    REQUIRE(range);
    CHECK_THAT(range->first, WithinAbs(0.0, 1e-6));
    CHECK_THAT(range->second, WithinAbs(kMaxOpening, 1e-6));
    CHECK_THAT(travelsForOpening(w, h, 80.0).at("Moving jaw"), WithinAbs(30.0, 1e-6));
    // It holds stock: the fixed jaw on the stock's side, the jaw tops the grip depth above its
    // bottom, centred across the jaws.
    SetupWorkholding placement;
    placement.templateId = w.id;
    placement.rotation = 90;
    const WorkholdingPose pose = poseWorkholding(w, placement, kStock);
    CHECK_THAT(pose.opening, WithinAbs(62.0, 1e-9));
    CHECK(near(pose.templateToWcs * Vec3(0, kFixedFace, kJawTop), Vec3(51, 0, -31 + kGripDepth)));
    // The mount: the bottom centre of all the parts.
    CHECK(near(datumAt(w, w.mount, {}).point, Vec3(0, kBaseLength / 2 - 10, 0)));

    // The moving jaw's face on a part that does not move: nothing would open the jaws.
    WorkholdingAnswers wrong = a;
    wrong.moving = {in.id(0)};
    CHECK_THROWS_WITH(buildWorkholding(wrong, in.package.workholding.parts, in.modelFn()),
                      ContainsSubstring("moving part"));
}

TEST_CASE("up snaps to the model's axes and is checked against the jaw tops",
          "[document][workholding][up]") {
    CHECK(modelAxisIndex(Vec3(0, 2, 0)) == 2);
    CHECK(modelAxisIndex(Vec3(0, 1, 0.01)) == -1);
    CHECK(modelDirectionText(-Vec3::UnitZ()) == "-Z");
    CHECK(modelDirectionText(Vec3(1, 0, 1)) == "0.707, 0, 0.707");
    // Within a few degrees of an axis: that axis; further off: the nearest one, not taken.
    const UpSnap near = snapUp(Vec3(0.02, 1, 0));
    CHECK(near.snapped);
    CHECK(near.axis == 2);
    CHECK_THAT(near.degrees, WithinAbs(std::atan(0.02) * 180.0 / std::numbers::pi, 1e-9));
    const UpSnap off = snapUp(Vec3(0.5, 1, 0));
    CHECK_FALSE(off.snapped);
    CHECK(off.axis == 2);
    CHECK_THAT(off.degrees, WithinAbs(std::atan(0.5) * 180.0 / std::numbers::pi, 1e-9));
    CHECK(snapUp(-Vec3::UnitX()).axis == 1);

    WorkholdingDatum d;
    d.shape = DatumShape::Line;
    d.direction = Vec3(0, 0, 3);
    CHECK(upFromDatum(d)->isApprox(Vec3::UnitZ()));
    CHECK(upFromDatum(d, true)->isApprox(-Vec3::UnitZ()));
    d.shape = DatumShape::Point;
    d.direction = Vec3::Zero(); // a vertex
    CHECK_FALSE(upFromDatum(d));

    // A vise drawn Y-up: the wizard's jaw tops face the model's +Y, and so does its up.
    const Imported in = importParts("selfcentring_yup_assembly.step");
    WorkholdingAnswers a;
    a.type = FixtureType::SelfCentringVise;
    a.opposite = {in.id(1)};
    a.moving = {in.id(2)};
    a.faceA = in.face(1, plane(-Vec3::UnitZ()));
    a.faceB = in.face(2, plane(Vec3::UnitZ()));
    a.top = in.face(2, plane(Vec3::UnitY()));
    WorkholdingTemplate w = buildWorkholding(a, in.package.workholding.parts, in.modelFn());
    CHECK(w.up.isApprox(Vec3::UnitY()));
    CHECK_FALSE(upMismatch(w));
    // Picking the jaw-top face on the exact geometry gives +Y too.
    const WorkholdingPart& jaw = in.package.workholding.parts[2];
    const WorkholdingDatum top =
        pickedDatum("", jaw, *in.modelOf(jaw), cad::SubShapeType::Face, a.top->index);
    CHECK(snapUp(*upFromDatum(top)).axis == 2);
    // Posed in a setup, its up (not the model's Z) stands along the WCS up: what a placement on
    // the machine seats on the face it is put on (workUp, DL-0102).
    {
        SetupWorkholding sw;
        sw.templateId = w.id;
        const WorkholdingPose pose =
            poseWorkholding(w, sw, geom3d::Aabb3{Vec3(-20, -15, -20), Vec3(20, 15, 0)});
        CHECK((pose.templateToWcs.linear() * w.up).isApprox(Vec3::UnitZ()));
        CHECK_FALSE(pose.templateToWcs.linear().col(2).isApprox(Vec3::UnitZ()));
    }
    // Saved with up +X (upright on screen, sideways for the stock): the jaw tops disagree.
    w.up = Vec3::UnitX();
    const auto mismatch = upMismatch(w);
    REQUIRE(mismatch);
    CHECK(mismatch->seat == "Jaw tops");
    CHECK(mismatch->seatDirection.isApprox(Vec3::UnitY()));
    CHECK_THAT(mismatch->degrees, WithinAbs(90.0, 1e-9));
    // A degree off is within the tolerance; no seat, nothing to compare.
    w.up = Vec3(std::tan(0.5 * std::numbers::pi / 180.0), 1, 0);
    CHECK_FALSE(upMismatch(w));
    w.holdings.clear();
    w.up = Vec3::UnitX();
    CHECK_FALSE(upMismatch(w));
}

TEST_CASE("the setup wizard's self-centring vise moves its jaws together",
          "[document][workholding][wizard]") {
    using namespace fixtures::selfcentring;
    const Imported in = importParts("selfcentring_assembly.step");
    WorkholdingAnswers a;
    a.type = FixtureType::SelfCentringVise;
    a.opposite = {in.id(1)};
    a.moving = {in.id(2)};
    a.faceA = in.face(1, plane(Vec3::UnitY()));
    a.faceB = in.face(2, plane(-Vec3::UnitY()));
    a.top = in.face(2, plane(Vec3::UnitZ()));
    a.minOpening = 20.0;
    a.maxOpening = kMaxOpening;
    const WorkholdingTemplate w = buildWorkholding(a, in.package.workholding.parts, in.modelFn());
    CHECK(w.validate().empty());
    REQUIRE(w.members.size() == 2);
    CHECK(w.members[1].linkedTo == w.members[0].name);
    CHECK(w.members[1].direction.isApprox(-w.members[0].direction));
    const StockHolding& h = w.holdings.front();
    const auto range = openingRange(w, h);
    REQUIRE(range);
    CHECK_THAT(range->first, WithinAbs(20.0, 1e-6));
    CHECK_THAT(range->second, WithinAbs(kMaxOpening, 1e-6));
    // One opening drives both jaws: each travels half the change, the centre stays put.
    const auto travel = travelsForOpening(w, h, 90.0);
    CHECK_THAT(travel.at("Moving jaw"), WithinAbs(20.0, 1e-6));
    CHECK_THAT(travel.at("Opposite jaw"), WithinAbs(20.0, 1e-6));
    CHECK_THAT(holdingOpening(w, h, travel), WithinAbs(90.0, 1e-6));
    SetupWorkholding placement;
    placement.templateId = w.id;
    placement.rotation = 90;
    const geom3d::Aabb3 stock{Vec3(0, 0, -20), Vec3(80, 70, 0)};
    const WorkholdingPose pose = poseWorkholding(w, placement, stock);
    CHECK_THAT((pose.templateToWcs.inverse() * Vec3(40, 35, -20)).y(), WithinAbs(0.0, 1e-9));
}

TEST_CASE("the setup wizard's dovetail and seat", "[document][workholding][wizard]") {
    SECTION("dovetail") {
        using namespace fixtures::dovetail;
        const Imported in = importParts("dovetail_assembly.step");
        WorkholdingAnswers a;
        a.type = FixtureType::Dovetail;
        a.moving = {in.id(2)};
        a.faceA = in.face(1, leaning(1.0));
        a.faceB = in.face(2, leaning(-1.0));
        a.top = in.face(1, plane(Vec3::UnitZ()));
        a.tenonDepth = kDepth;
        a.minOpening = 25.0;
        a.maxOpening = 50.0;
        const WorkholdingTemplate w =
            buildWorkholding(a, in.package.workholding.parts, in.modelFn());
        CHECK(w.validate().empty());
        const StockHolding& h = w.holdings.front();
        CHECK(h.kind == HoldingKind::Dovetail);
        CHECK_THAT(holdingOpening(w, h, {}), WithinAbs(kModelledWidth, 1e-6));
        SetupWorkholding placement;
        placement.templateId = w.id;
        placement.rotation = 90;
        const WorkholdingPose pose =
            poseWorkholding(w, placement, {Vec3(0, 0, -20), Vec3(60, 40, 0)});
        CHECK(near(pose.templateToWcs.inverse() * Vec3(30, 20, -20), Vec3(0, 0, kSeat - kDepth),
                   1e-6));
        // Both flanks fixed: no member, no range.
        WorkholdingAnswers fixedFlanks = a;
        fixedFlanks.moving.clear();
        const WorkholdingTemplate f =
            buildWorkholding(fixedFlanks, in.package.workholding.parts, in.modelFn());
        CHECK(f.members.empty());
        CHECK_FALSE(openingRange(f, f.holdings.front()));
        CHECK(f.findDatum("Flank A"));
        CHECK(f.findDatum("Flank B"));
        CHECK(f.holdings.front().slotOffsets.empty());
    }
    SECTION("a dovetail's locating pins give the tenon its slots") {
        using namespace fixtures::dovetail;
        Imported in = importParts("dovetail_assembly.step");
        CancelToken cancel;
        NullProgress progress;
        // A 6 mm pin standing on the floor, 4 mm tall: 10 mm along the dovetail from its
        // middle and 8 mm across, towards the second jaw. Its top is 2 mm below the seat.
        const auto addPin = [&](const Vec3& base, double radius, double height) {
            const WorkholdingPart part = addWorkholdingPart(
                in.package, "Pin", cad::cylinderSolid(base, Vec3::UnitZ(), radius, height));
            in.models.emplace(part.sha256,
                              cad::Model::importStepData(in.package.files.at(part.sha256), "Pin",
                                                         cancel, progress));
            return in.package.workholding.parts.size() - 1;
        };
        const auto round = [](const cad::DatumGeometry& g) {
            return g.shape == cad::DatumGeometry::Shape::Axis;
        };
        WorkholdingAnswers a;
        a.type = FixtureType::Dovetail;
        a.faceA = in.face(1, leaning(1.0));
        a.faceB = in.face(2, leaning(-1.0));
        a.top = in.face(1, plane(Vec3::UnitZ()));
        // Where the wizard's holding has its middle and its axes.
        const WorkholdingTemplate bare =
            buildWorkholding(a, in.package.workholding.parts, in.modelFn());
        const StockHolding& held = bare.holdings.front();
        const Vec3 pa = datumAt(bare, held.faceA, {}).point;
        const Vec3 pb = datumAt(bare, held.faceB, {}).point;
        Vec3 across = pb - pa;
        across.z() = 0.0;
        across.normalize();
        const Vec3 along = Vec3::UnitZ().cross(across);
        const Vec3 middle = 0.5 * (pa + pb);
        const Vec3 at = middle + 10.0 * along + 8.0 * across;
        const std::size_t pin = addPin(Vec3(at.x(), at.y(), kBaseTop), 3.0, 4.0);
        a.pins = {in.face(pin, round)};
        const WorkholdingTemplate w =
            buildWorkholding(a, in.package.workholding.parts, in.modelFn());
        CHECK(w.validate().empty());
        const StockHolding& h = w.holdings.front();
        REQUIRE(h.slotOffsets.size() == 1);
        CHECK_THAT(h.slotOffsets[0], WithinAbs(10.0, 1e-6));
        REQUIRE(h.slotAcross.size() == 1);
        CHECK_THAT(h.slotAcross[0], WithinAbs(8.0, 1e-6)); // opens to flank B's side
        CHECK_THAT(h.slotWidth, WithinAbs(6.0, 1e-9));
        // The tenon reaches the floor less the clearance; the slot is as deep as it.
        const double tenon = (kSeat - kBaseTop) - 0.5;
        CHECK_THAT(h.tenonDepth(), WithinAbs(tenon, 1e-6));
        const DovetailTenon t = dovetailTenon(w, h);
        CHECK_NOTHROW(checkDovetailBlank(t, Vec3(60.0, 80.0, 25.0)));
        // A typed size the pin does not fit is refused: the holding keeps no pin to tell by.
        a.slotWidth = 5.0;
        CHECK_THROWS_WITH(buildWorkholding(a, in.package.workholding.parts, in.modelFn()),
                          ContainsSubstring("slot width 5.000 mm is less than the locating "
                                            "pin's diameter of 6.000 mm"));
        // A typed width is used; a second pin on the other side, thicker and taller.
        a.slotWidth = 9.0;
        const Vec3 other = middle - 20.0 * along - 9.0 * across;
        const std::size_t second = addPin(Vec3(other.x(), other.y(), kBaseTop), 4.0, 5.0);
        a.pins.push_back(in.face(second, round));
        const WorkholdingTemplate two =
            buildWorkholding(a, in.package.workholding.parts, in.modelFn());
        const StockHolding& h2 = two.holdings.front();
        CHECK(h2.slotOffsets.size() == 2);
        CHECK_THAT(h2.slotAcross[1], WithinAbs(-9.0, 1e-6));
        CHECK_THAT(h2.slotWidth, WithinAbs(9.0, 1e-9));
        const DovetailPins read = dovetailPins(two, h2, a.pins, in.modelFn());
        CHECK_THAT(read.diameter, WithinAbs(8.0, 1e-9));
        CHECK_THAT(read.top, WithinAbs(1.0, 1e-6));
        // The same pin picked twice is one pin; a flat face is no pin.
        std::vector<WorkholdingPick> twice{a.pins[0], a.pins[0]};
        CHECK(dovetailPins(two, h2, twice, in.modelFn()).along.size() == 1);
        CHECK_THROWS_WITH(dovetailPins(two, h2, {*a.top}, in.modelFn()),
                          ContainsSubstring("picked by its round side"));
        // A pin whose top does not reach the tenon's bottom has no slot to be in: the first
        // pin's top is 2 mm below the seat, which a 3 mm tenon reaches and a 1.5 mm one does not.
        a.pins.pop_back();
        a.tenonDepth = 3.0;
        CHECK_NOTHROW(buildWorkholding(a, in.package.workholding.parts, in.modelFn()));
        a.tenonDepth = 1.5;
        CHECK_THROWS_WITH(buildWorkholding(a, in.package.workholding.parts, in.modelFn()),
                          ContainsSubstring("the pin does not reach its slot"));
        // Each pin is checked, not only the tallest: a second one 1 mm tall (5 below the seat)
        // beside the first does not reach a 3 mm tenon's bottom.
        a.tenonDepth = 3.0;
        const Vec3 low = middle - 25.0 * along + 5.0 * across;
        const std::size_t shortPin = addPin(Vec3(low.x(), low.y(), kBaseTop), 3.0, 1.0);
        a.pins.push_back(in.face(shortPin, round));
        CHECK_THROWS_WITH(buildWorkholding(a, in.package.workholding.parts, in.modelFn()),
                          ContainsSubstring("top is 5.000 mm below the seat"));
        a.pins.pop_back();
        a.tenonDepth = 0.0;
        // A stepped pin is its whole height, whichever of its round faces is picked: a step
        // 4 mm tall (2 below the seat) with a thinner one on it that ends 2 above the seat.
        const Vec3 third = middle + 25.0 * along + 5.0 * across;
        const Vec3 foot(third.x(), third.y(), kBaseTop);
        const WorkholdingPart stepped =
            addWorkholdingPart(in.package, "Stepped pin",
                               cad::compound({cad::cylinderSolid(foot, Vec3::UnitZ(), 3.0, 4.0),
                                              cad::cylinderSolid(foot + 4.0 * Vec3::UnitZ(),
                                                                 Vec3::UnitZ(), 2.0, 4.0)}));
        in.models.emplace(stepped.sha256,
                          cad::Model::importStepData(in.package.files.at(stepped.sha256),
                                                     "Stepped pin", cancel, progress));
        WorkholdingPick lower{stepped.id, cad::SubShapeType::Face, 0, std::nullopt};
        const cad::Model& both = *in.modelOf(stepped);
        for (int f = 1; f <= cad::subShapeCount(both, cad::SubShapeType::Face); ++f) {
            const cad::SubShapeGeometry g = cad::subShapeGeometry(both, cad::SubShapeType::Face, f);
            if (g.kind == cad::SubShapeGeometry::Kind::Cylinder &&
                std::abs(g.radius - 3.0) < 1e-6) {
                lower.index = f;
            }
        }
        REQUIRE(lower.index > 0);
        const WorkholdingTemplate with =
            buildWorkholding(a, in.package.workholding.parts, in.modelFn());
        CHECK_THAT(dovetailPins(with, with.holdings.front(), {lower}, in.modelFn()).top,
                   WithinAbs(-2.0, 1e-6));
        a.pins = {lower};
        CHECK_THROWS_WITH(buildWorkholding(a, in.package.workholding.parts, in.modelFn()),
                          ContainsSubstring("above the seat"));
    }
    SECTION("seat") {
        using namespace fixtures::plate;
        const Imported in = importParts("plate_assembly.step");
        WorkholdingAnswers a;
        a.type = FixtureType::Seat;
        a.top = in.face(0, plane(Vec3::UnitZ()));
        a.anchor = {0, 0, 0};
        const WorkholdingTemplate w =
            buildWorkholding(a, in.package.workholding.parts, in.modelFn());
        CHECK(w.validate().empty());
        SetupWorkholding placement;
        placement.templateId = w.id;
        const WorkholdingPose pose =
            poseWorkholding(w, placement, {Vec3(0, 0, -20), Vec3(60, 40, 0)});
        CHECK(near(pose.templateToWcs.inverse() * Vec3(0, 0, -20),
                   Vec3(kLength / 2, kWidth / 2, kThickness)));
    }
}

namespace {

/// The first round face of part `index` with this radius.
WorkholdingPick roundFace(const Imported& in, std::size_t index, double radius) {
    const WorkholdingPart& part = in.package.workholding.parts.at(index);
    const cad::Model& m = *in.modelOf(part);
    for (int f = 1; f <= cad::subShapeCount(m, cad::SubShapeType::Face); ++f) {
        const cad::SubShapeGeometry g = cad::subShapeGeometry(m, cad::SubShapeType::Face, f);
        if (g.kind == cad::SubShapeGeometry::Kind::Cylinder && std::abs(g.radius - radius) < 1e-6) {
            return {part.id, cad::SubShapeType::Face, f, std::nullopt};
        }
    }
    FAIL("no such round face");
    return {};
}

/// A bar of this diameter on WCS Z from Z -105 to 1 (the chuck project's stock, Ø32).
geom3d::Aabb3 bar(double diameter) {
    return {Vec3(-diameter / 2, -diameter / 2, -105), Vec3(diameter / 2, diameter / 2, 1)};
}

} // namespace

TEST_CASE("workholding parts removed and merged", "[document][workholding][wizard]") {
    using namespace fixtures::selfcentring;
    // Base, the first jaw in two bodies, the second jaw, a riser.
    Imported in = importParts("selfcentring_extras.step");
    WorkholdingPackage& pkg = in.package;
    REQUIRE(pkg.workholding.parts.size() == 5);
    const Uuid riser = in.id(4);
    pkg.workholding.datums.push_back(pickedDatum("On the riser", pkg.workholding.parts[4],
                                                 *in.modelOf(pkg.workholding.parts[4]),
                                                 cad::SubShapeType::Face, 1));
    removeWorkholdingPart(pkg, riser);
    CHECK(pkg.workholding.parts.size() == 4);
    CHECK(pkg.files.size() == 4);
    CHECK(pkg.workholding.datums.empty()); // picked on the riser
    CHECK_THROWS(removeWorkholdingPart(pkg, riser));

    // The first jaw's bodies as one part, in the first one's place, with both solids.
    pkg.workholding.parts[1].member = "Jaw";
    const Uuid a = in.id(1), b = in.id(2), second = in.id(3);
    CHECK_THROWS(mergeWorkholdingParts(pkg, {a}, "Jaw -Y", in.modelFn()));
    const WorkholdingPart merged = mergeWorkholdingParts(pkg, {a, b}, "Jaw -Y", in.modelFn());
    REQUIRE(pkg.workholding.parts.size() == 3);
    CHECK(pkg.workholding.parts[1].id == merged.id);
    CHECK(merged.name == "Jaw -Y");
    CHECK(merged.member == "Jaw");
    CHECK(pkg.files.size() == 3);
    CancelToken cancel;
    NullProgress progress;
    const cad::Model m =
        cad::Model::importStepData(pkg.files.at(merged.sha256), "merged", cancel, progress);
    CHECK(m.info().solids == 2);
    CHECK_THAT(m.info().bounds.max.z(), WithinAbs(kJawTop, 1e-6));
    CHECK_THAT(m.info().bounds.min.z(), WithinAbs(kBaseTop, 1e-6));

    // The wizard sets the merged vise up as the one-body jaws.
    in.models.emplace(merged.sha256, m);
    WorkholdingAnswers ans;
    ans.type = FixtureType::SelfCentringVise;
    ans.opposite = {merged.id};
    ans.moving = {second};
    ans.faceA = in.face(1, plane(Vec3::UnitY()));
    ans.faceB = in.face(2, plane(-Vec3::UnitY()));
    ans.top = in.face(2, plane(Vec3::UnitZ()));
    ans.minOpening = 20.0;
    ans.maxOpening = kMaxOpening;
    const WorkholdingTemplate w = buildWorkholding(ans, pkg.workholding.parts, in.modelFn());
    CHECK(w.validate().empty());
    CHECK_THAT(holdingOpening(w, w.holdings.front(), {}), WithinAbs(kModelledOpening, 1e-6));
}

TEST_CASE("the setup wizard's chuck grips a bar, its jaws together",
          "[document][workholding][wizard][chuck]") {
    using namespace fixtures::chuck;
    const Imported in = importParts("chuck_assembly.step");
    WorkholdingAnswers a;
    a.type = FixtureType::Chuck;
    CHECK(missingAnswers(a).size() == 4);
    a.moving = {in.id(1), in.id(2), in.id(3)};
    a.axis = roundFace(in, 0, kBore / 2);
    a.faceA = in.face(1, plane(-Vec3::UnitX())); // the first jaw's face towards the axis
    a.top = in.face(1, plane(Vec3::UnitZ()));
    a.minOpening = kMinDiameter;
    a.maxOpening = kMaxDiameter;
    a.gripDepth = kGripLength;
    REQUIRE(missingAnswers(a).empty());
    const WorkholdingTemplate w = buildWorkholding(a, in.package.workholding.parts, in.modelFn());
    CHECK(w.validate().empty());
    CHECK(w.up.isApprox(Vec3::UnitZ()));
    // Three jaws, each its own member moving radially, the second and third following the first.
    REQUIRE(w.members.size() == 3);
    CHECK(w.members[0].direction.isApprox(Vec3::UnitX(), 1e-9));
    for (std::size_t i = 1; i < 3; ++i) {
        CHECK(w.members[i].linkedTo == w.members[0].name);
        CHECK_THAT(w.members[i].direction.dot(Vec3::UnitX()), WithinAbs(-0.5, 1e-9));
        CHECK_THAT(w.members[i].direction.z(), WithinAbs(0.0, 1e-9));
    }
    CHECK(w.parts[0].member.empty());
    CHECK(w.parts[1].member == w.members[0].name);
    const StockHolding& h = w.holdings.front();
    CHECK(h.kind == HoldingKind::Chuck);
    CHECK_THAT(holdingOpening(w, h, {}), WithinAbs(2 * kGripRadius, 1e-6));
    const auto range = openingRange(w, h);
    REQUIRE(range);
    CHECK_THAT(range->first, WithinAbs(kMinDiameter, 1e-6));
    CHECK_THAT(range->second, WithinAbs(kMaxDiameter, 1e-6));
    for (const auto& [member, travel] : travelsForOpening(w, h, 32.0)) {
        CHECK_THAT(travel, WithinAbs(16.0 - kGripRadius, 1e-6));
    }

    // On a Ø32 bar: centred on WCS Z, the jaw front 15 mm up from the bar's end, the first jaw
    // closed on the bar's side towards +X.
    SetupWorkholding placement;
    placement.templateId = w.id;
    const WorkholdingPose pose = poseWorkholding(w, placement, bar(32.0));
    CHECK_THAT(pose.opening, WithinAbs(32.0, 1e-9));
    CHECK(near(pose.templateToWcs * Vec3(0, 0, kJawFront), Vec3(0, 0, -105 + kGripLength)));
    CHECK(near(partOn(pose, "Jaw 1").toWcs * Vec3(kGripRadius, 0, kJawFront),
               Vec3(16, 0, -105 + kGripLength)));
    // A typed grip length and opening.
    placement.gripDepth = 25.0;
    placement.jaws = JawSetting::Opening;
    placement.opening = 40.0;
    const WorkholdingPose open = poseWorkholding(w, placement, bar(32.0));
    CHECK(near(open.templateToWcs * Vec3(0, 0, kJawFront), Vec3(0, 0, -80)));
    CHECK_THAT(open.travel.at("Jaw 3"), WithinAbs(20.0 - kGripRadius, 1e-6));
    // Larger than it opens.
    placement.jaws = JawSetting::OnStock;
    CHECK_THROWS_WITH(poseWorkholding(w, placement, bar(140.0)),
                      StartsWith("the jaws can't reach \u00d8140.000 mm: they grip \u00d8"));

    // The gripping face must be on a jaw.
    WorkholdingAnswers onBody = a;
    onBody.faceA = in.face(0, plane(Vec3::UnitZ()));
    CHECK_THROWS(buildWorkholding(onBody, in.package.workholding.parts, in.modelFn()));
    // Every jaw: one jaw alone is not a chuck.
    WorkholdingAnswers oneJaw = a;
    oneJaw.moving = {in.id(1)};
    CHECK_THROWS_WITH(buildWorkholding(oneJaw, in.package.workholding.parts, in.modelFn()),
                      ContainsSubstring("every jaw"));
}

TEST_CASE("the setup wizard's collet chuck grips stock from its smallest diameter to its largest",
          "[document][workholding][wizard][chuck]") {
    using namespace fixtures::collet;
    const Imported in = importParts("collet_assembly.step");
    WorkholdingAnswers a;
    a.type = FixtureType::Collet;
    CHECK(missingAnswers(a).size() == 3);
    a.axis = roundFace(in, 1, kBore / 2);
    a.faceA = roundFace(in, 1, kBore / 2); // the bore: a point on it at its radius
    a.top = in.face(1, plane(Vec3::UnitZ()));
    a.minOpening = kMinStock;
    a.maxOpening = kMaxStock;
    a.gripDepth = kGripLength;
    const WorkholdingTemplate w = buildWorkholding(a, in.package.workholding.parts, in.modelFn());
    CHECK(w.validate().empty());
    CHECK(w.members.empty());
    const StockHolding& h = w.holdings.front();
    CHECK(h.minDiameter == kMinStock);
    CHECK(h.maxDiameter == kMaxStock);
    CHECK_THAT(holdingOpening(w, h, {}), WithinAbs(kBore, 1e-6));
    CHECK_FALSE(openingRange(w, h));
    SetupWorkholding placement;
    placement.templateId = w.id;
    for (const double d : {20.0, 19.6}) {
        const WorkholdingPose pose = poseWorkholding(w, placement, bar(d));
        CHECK_THAT(pose.opening, WithinAbs(d, 1e-6));
        CHECK(near(pose.templateToWcs * Vec3(0, 0, kFront), Vec3(0, 0, -105 + kGripLength)));
    }
    CHECK_THROWS_WITH(poseWorkholding(w, placement, bar(19.4)),
                      StartsWith("the collet can't hold \u00d819.400 mm"));
    CHECK_THROWS_WITH(poseWorkholding(w, placement, bar(20.2)),
                      StartsWith("the collet can't hold \u00d820.200 mm"));

    // An ER collet chuck: any of its collets, so stock larger than the collet as modelled. The
    // collet is not resized.
    WorkholdingAnswers er = a;
    er.minOpening = 3;
    er.maxOpening = 26;
    const WorkholdingTemplate erChuck =
        buildWorkholding(er, in.package.workholding.parts, in.modelFn());
    for (const double d : {3.0, 25.0}) {
        const WorkholdingPose pose = poseWorkholding(erChuck, placement, bar(d));
        CHECK_THAT(pose.opening, WithinAbs(d, 1e-6));
        CHECK(pose.warnings.empty());
        CHECK(near(pose.templateToWcs * Vec3(0, 0, kFront), Vec3(0, 0, -105 + kGripLength)));
    }
    CHECK_THROWS_WITH(poseWorkholding(erChuck, placement, bar(27)),
                      StartsWith("the collet can't hold \u00d827.000 mm: it holds \u00d83.000"));
    // The largest diameter must be larger than the smallest.
    er.maxOpening = 3;
    REQUIRE_FALSE(missingAnswers(er).empty());
    CHECK_THAT(missingAnswers(er).front(), ContainsSubstring("largest diameter"));
}

TEST_CASE("chuck templates: files and JSON", "[document][workholding][chuck]") {
    for (const char* file : {"chuck.ocamhold", "collet.ocamhold"}) {
        const WorkholdingPackage package = fixture(file);
        const WorkholdingTemplate& w = package.workholding;
        CHECK(w.validate().empty());
        const Json j = toJson(w);
        CHECK(j.at("version") == kWorkholdingVersion);
        CHECK(j.at("holdings").at(0).at("kind") == "chuck");
        CHECK(workholdingFromJson(j, file) == w);
    }
    // An earlier draft gave a collet a grip range below its bore as modelled.
    {
        const WorkholdingTemplate collet = fixture("collet.ocamhold").workholding;
        Json j = toJson(collet);
        Json& h = j.at("holdings").at(0);
        h.erase("min_diameter");
        h.erase("max_diameter");
        h["grip_range"] = 0.5;
        const WorkholdingTemplate read = workholdingFromJson(j, "draft");
        CHECK_THAT(read.holdings.front().minDiameter,
                   WithinAbs(fixtures::collet::kBore - 0.5, 1e-6));
        CHECK_THAT(read.holdings.front().maxDiameter, WithinAbs(fixtures::collet::kBore, 1e-6));
        // No grip range either: its bore exactly.
        h.erase("grip_range");
        const WorkholdingTemplate bore = workholdingFromJson(j, "draft");
        CHECK_THAT(bore.holdings.front().minDiameter, WithinAbs(fixtures::collet::kBore, 1e-6));
        CHECK_THAT(bore.holdings.front().maxDiameter, WithinAbs(fixtures::collet::kBore, 1e-6));
    }
    // A holding without its axis is reported.
    WorkholdingTemplate w = fixture("chuck.ocamhold").workholding;
    w.holdings.front().axis.clear();
    CHECK_FALSE(w.validate().empty());
}

TEST_CASE("jaw mounts and jaw sets: JSON and validation", "[document][workholding][jaws]") {
    // A chuck that takes jaw sets: its own jaws stay, marked as top jaws.
    WorkholdingTemplate chuck = fixture("chuck.ocamhold").workholding;
    WorkholdingDatum seat;
    seat.name = "Jaw seat";
    seat.kind = DatumKind::Typed;
    seat.member = "Jaw 1";
    seat.point = Vec3(40.0, 0.0, 30.0);
    seat.direction = Vec3::UnitZ();
    chuck.datums.push_back(seat);
    chuck.jawMount = JawMount{"Test jaws", "Jaw seat"};
    chuck.parts[1].topJaw = true;
    CHECK(chuck.validate().empty());
    const Json cj = toJson(chuck);
    CHECK(cj.at("jaw_mount") == Json{{"interface", "Test jaws"}, {"seat", "Jaw seat"}});
    CHECK(cj.at("parts").at(1).at("top_jaw") == true);
    CHECK(workholdingFromJson(cj, "chuck") == chuck);
    // An earlier draft's mount fields are read past.
    Json draft = cj;
    draft["jaw_mount"]["pitch"] = 1.5;
    draft["jaw_mount"]["positions"] = Json::array({0, 12});
    CHECK(workholdingFromJson(draft, "draft") == chuck);

    // A jaw set: one jaw, no members or holdings.
    WorkholdingTemplate jaws;
    jaws.name = "Step jaws (test)";
    WorkholdingPart jaw = chuck.parts[1];
    jaw.member.clear();
    jaw.topJaw = false;
    jaws.parts = {jaw};
    const auto typed = [](const char* name, const Vec3& at, const Vec3& dir) {
        WorkholdingDatum d;
        d.name = name;
        d.kind = DatumKind::Typed;
        d.point = at;
        d.direction = dir;
        return d;
    };
    jaws.datums = {typed("Seat", Vec3::Zero(), Vec3::UnitZ()),
                   typed("Grip 1", Vec3(-10, 0, 10), -Vec3::UnitX()),
                   typed("Stop 1", Vec3(-12, 0, 5), Vec3::UnitZ()),
                   typed("Front", Vec3(0, 0, 30), Vec3::UnitZ())};
    // Two ways on, as a vise's holdings: the jaw as made, and turned round on its seat.
    jaws.jawSet =
        JawSet{"test  JAWS",
               JawSet::Kind::Hard,
               "Front",
               {{"OD", "Seat", -Vec3::UnitX(), {{"Step 1", "Grip 1", "Stop 1"}}},
                {"Reversed (ID)", "Seat", Vec3::UnitX(), {{"Step 1", "Grip 1", "Stop 1"}}}}};
    CHECK(jaws.validate().empty());
    const Json jj = toJson(jaws);
    CHECK(jj.at("holdings").empty());
    CHECK(jj.at("jaw_set").at("kind") == "hard");
    CHECK(jj.at("jaw_set").at("options").size() == 2);
    CHECK(jj.at("jaw_set").at("options").at(1).at("name") == "Reversed (ID)");
    CHECK_FALSE(jj.at("jaw_set").contains("seat"));
    CHECK(workholdingFromJson(jj, "jaws") == jaws);
    // An earlier draft's set, its one way on beside its interface: read as one option.
    Json one = jj;
    const Json first = one["jaw_set"]["options"][0];
    one["jaw_set"].erase("options");
    for (const char* key : {"seat", "inward", "steps"}) {
        one["jaw_set"][key] = first.at(key);
    }
    const WorkholdingTemplate oneWay = workholdingFromJson(one, "draft");
    REQUIRE(oneWay.jawSet);
    REQUIRE(oneWay.jawSet->options.size() == 1);
    CHECK(oneWay.jawSet->options.front().name == "Normal");
    CHECK(oneWay.jawSet->options.front().steps == jaws.jawSet->options.front().steps);
    CHECK(oneWay.jawSet->findOption("") == &oneWay.jawSet->options.front());
    CHECK(jaws.jawSet->findOption("Reversed (ID)") == &jaws.jawSet->options[1]);
    CHECK_FALSE(jaws.jawSet->findOption("Upside down"));

    // What is wrong is said.
    WorkholdingTemplate bad = jaws;
    bad.jawSet->kind = JawSet::Kind::Soft;
    bad.jawSet->front.clear();
    bad.jawSet->options[0].steps.push_back({"Step 1", "Grip 1", "Nowhere"});
    bad.jawSet->options[1].name = "OD";
    std::string all;
    for (const std::string& issue : bad.validate()) {
        all += issue + "; ";
    }
    CHECK_THAT(all, ContainsSubstring("bored back from it"));
    CHECK_THAT(all, ContainsSubstring("steps need different"));
    CHECK_THAT(all, ContainsSubstring("its faces must be datums"));
    CHECK_THAT(all, ContainsSubstring("options need different"));
    WorkholdingTemplate noSeat = chuck;
    noSeat.jawMount->seat = "Nowhere";
    CHECK_FALSE(noSeat.validate().empty());

    // Version 3 had neither: a chuck keeps its own jaws.
    Json v3 = toJson(fixture("chuck.ocamhold").workholding);
    v3["version"] = 3;
    const WorkholdingTemplate old = workholdingFromJson(v3, "v3");
    CHECK_FALSE(old.jawMount);
    CHECK(std::none_of(old.parts.begin(), old.parts.end(),
                       [](const WorkholdingPart& p) { return p.topJaw; }));

    // The setup's choices, in the project.
    Project project;
    project.workholdings = {chuck, jaws};
    Setup setup;
    setup.name = "Second op";
    SetupWorkholding sw;
    sw.templateId = chuck.id;
    sw.jawSet = jaws.id;
    sw.jawOption = "Reversed (ID)";
    sw.grip = GripSide::Inside;
    sw.step = "Step 1";
    sw.stopOffset = 4.5;
    sw.softBore = SoftBore{std::nullopt, 0.05, 12.0, 30.0};
    setup.workholding = sw;
    project.setups = {setup};
    const Project back = projectFromJson(toJson(project));
    REQUIRE(back.setups.front().workholding);
    CHECK(*back.setups.front().workholding == sw);
    // An earlier draft's setup fields are read past.
    Json drafted = toJson(project);
    drafted["setups"][0]["workholding"]["jaw_reversed"] = true;
    drafted["setups"][0]["workholding"]["serration"] = 7;
    CHECK(*projectFromJson(drafted).setups.front().workholding == sw);
    // An option the set does not have is said.
    Project wrong = project;
    wrong.setups.front().workholding->jawOption = "Upside down";
    std::string wrongIssues;
    for (const std::string& issue : wrong.validate()) {
        wrongIssues += issue + "; ";
    }
    CHECK_THAT(wrongIssues, ContainsSubstring("has no option 'Upside down'"));
    // A jaw set no setup uses goes; one that a setup uses stays.
    Project used = back;
    removeUnusedWorkholdings(used);
    CHECK(used.workholdings.size() == 2);
}

namespace {

/// The test chuck's project, its chuck taking jaw sets: a seat on master jaw 1's top at radius 50,
/// 1.5 mm pitch, positions 0 to 20; and a jaw set made of one of its jaws (a box X 25..70,
/// Y -10..10, Z 60..100): seated at the middle of its bottom, in towards -X, gripping on its
/// inner face (X 25, so 22.5 in from the seat) and stopping the work 10 above the seat.
struct JawSetup {
    JawSetup() {
        doc = Document::open(kFixtures / "chuck_project.ocam");
        setupId = doc.project().setups.front().id;
        const auto typed = [](const char* name, const Vec3& at, const Vec3& dir,
                              const char* member = "") {
            WorkholdingDatum d;
            d.name = name;
            d.kind = DatumKind::Typed;
            d.member = member;
            d.point = at;
            d.direction = dir;
            return d;
        };
        ::ocam::test::edit(doc).modify("Jaws", [&](Project& p) {
            WorkholdingTemplate& chuck = p.workholdings.front();
            chuck.datums.push_back(typed("Jaw seat", Vec3(50, 0, 100), Vec3::UnitZ(), "Jaw 1"));
            chuck.jawMount = JawMount{"Test jaws", "Jaw seat"};
            for (WorkholdingPart& part : chuck.parts) {
                part.topJaw = !part.member.empty();
            }
            WorkholdingPart jaw = chuck.parts[1];
            jaw.member.clear();
            jaw.topJaw = false;
            WorkholdingTemplate hard;
            hard.name = "Step jaws (test)";
            hard.parts = {jaw};
            hard.datums = {typed("Seat", Vec3(47.5, 0, 60), Vec3::UnitZ()),
                           typed("Grip", Vec3(25, 0, 80), -Vec3::UnitX()),
                           typed("Stop", Vec3(30, 0, 70), Vec3::UnitZ()),
                           typed("Front", Vec3(47.5, 0, 100), Vec3::UnitZ())};
            // The jaw as made grips outside; turned round on its seat, its step grips inside.
            hard.jawSet =
                JawSet{"test  JAWS",
                       JawSet::Kind::Hard,
                       "Front",
                       {{"OD", "Seat", -Vec3::UnitX(), {{"Inner", "Grip", "Stop"}}},
                        {"Reversed (ID)", "Seat", Vec3::UnitX(), {{"Inner", "Grip", "Stop"}}}}};
            WorkholdingTemplate soft = hard;
            soft.id = Uuid::generate();
            soft.name = "Soft jaws (test)";
            soft.jawSet->kind = JawSet::Kind::Soft;
            soft.jawSet->options = {
                {"Normal", "Seat", -Vec3::UnitX(), {{"Clamp", "Grip", "Stop"}}}};
            hardId = hard.id;
            softId = soft.id;
            p.workholdings.push_back(hard);
            p.workholdings.push_back(soft);
        });
    }
    void choose(const std::function<void(SetupWorkholding&)>& change) {
        ::ocam::test::edit(doc).modify(
            "Choose", [&](Project& p) { change(*p.findSetup(setupId)->workholding); });
    }
    const Setup& setup() const { return *doc.project().findSetup(setupId); }

    Document doc;
    Uuid setupId;
    Uuid hardId;
    Uuid softId;
};

} // namespace

TEST_CASE("jaw sets on a chuck's master jaws", "[document][workholding][jaws]") {
    JawSetup f;
    REQUIRE(f.doc.project().validate().empty());
    CHECK(jawSetFits(f.doc.project().workholdings.front(),
                     *f.doc.project().findWorkholding(f.hardId)));
    const auto pose = [&] {
        const auto p = setupWorkholdingPose(f.doc, f.setup());
        REQUIRE(p);
        return *p;
    };
    SECTION("hard step jaws grip the stock, seated as modelled") {
        f.choose([&](SetupWorkholding& w) { w.jawSet = f.hardId; });
        const WorkholdingPose p = pose();
        REQUIRE(p.jaws);
        const JawPlacement& j = *p.jaws;
        CHECK(j.option == "OD"); // not chosen: the first
        CHECK(j.step == "Inner");
        CHECK(j.outside);
        CHECK(j.gripDiameter == Approx(p.stockWidth));
        // The grip face's radius: 50 + travel - 22.5 = the stock's radius.
        const double r = 0.5 * p.stockWidth;
        CHECK(50.0 + j.travel - 22.5 == Approx(r));
        CHECK(p.warnings.empty());
        // The chuck's own jaws are out, the set's three are in, one on each master jaw, each
        // with an id of its own (views keep their models by id).
        int jaws = 0;
        std::set<Uuid> ids;
        for (const PosedPart& part : p.parts) {
            if (part.name.rfind("Jaw ", 0) == 0 && part.name.find(": ") != std::string::npos) {
                ++jaws;
                ids.insert(part.id);
                // Its grip face where the stock's surface is.
                const Vec3 grip = part.toWcs * Vec3(25, 0, 80);
                CHECK(grip.head<2>().norm() == Approx(0.5 * p.stockWidth).margin(1e-6));
            } else {
                CHECK(part.member.empty());
            }
        }
        CHECK(jaws == 3);
        CHECK(ids.size() == 3);
        // The stock's held end on the stop face.
        const PosedPart& first =
            *std::find_if(p.parts.begin(), p.parts.end(),
                          [](const PosedPart& x) { return x.name.rfind("Jaw 1:", 0) == 0; });
        CHECK((first.toWcs * Vec3(30, 0, 70)).z() == Approx(j.stopZ));

        // Stock the master jaws cannot reach is refused, as by any workholding, saying what the
        // step grips; shown, the jaws stand as far as they go, in error.
        f.choose([&](SetupWorkholding& w) {
            w.jaws = JawSetting::Opening;
            w.opening = 200.0;
        });
        CHECK_THROWS_WITH(pose(),
                          StartsWith("the jaws can't reach \u00d8200.000 mm: on step 'Inner' they "
                                     "grip \u00d8"));
        const auto shown = shownWorkholdingPose(f.doc, f.setup());
        REQUIRE(shown);
        REQUIRE(shown->outOfReach);
        CHECK(shown->outOfReach->step == "Inner");
        // Over master jaw 1's travel, -23 to 40: radius 27.5 + travel.
        CHECK(shown->outOfReach->from == Approx(2.0 * (27.5 - 23.0)));
        CHECK(shown->outOfReach->to == Approx(2.0 * (27.5 + 40.0)));
        REQUIRE(shown->jaws);
        CHECK(shown->jaws->travel == Approx(40.0));
        int marked = 0;
        for (const PosedPart& part : shown->parts) {
            if (part.name.find(": ") != std::string::npos) {
                marked += part.outOfReach ? 1 : 0;
            }
        }
        CHECK(marked == 3);
        CHECK_THAT(reachMessage(*shown->outOfReach, LengthUnit::Inch),
                   Equals("the jaws can't reach \u00d87.874 in: on step 'Inner' they grip "
                          "\u00d80.354\u20135.315 in"));
    }
    SECTION("the reversed option's step grips an inside diameter") {
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = f.hardId;
            w.jawOption = "Reversed (ID)";
        });
        CHECK_THROWS_WITH(pose(), ContainsSubstring("grips an outside diameter"));
        f.choose([&](SetupWorkholding& w) {
            w.grip = GripSide::Inside;
            w.jaws = JawSetting::Opening;
            w.opening = 120.0;
        });
        const WorkholdingPose p = pose();
        REQUIRE(p.jaws);
        CHECK_FALSE(p.jaws->outside);
        CHECK(p.jaws->option == "Reversed (ID)");
        // Turned round, the grip face stands 22.5 out from the seat.
        CHECK(50.0 + p.jaws->travel + 22.5 == Approx(60.0));
        // A bore the master jaws cannot reach is refused, by their range.
        f.choose([&](SetupWorkholding& w) { w.opening = 10.0; });
        CHECK_THROWS_WITH(pose(), StartsWith("the jaws can't reach \u00d810.000 mm"));
        // An option the set does not have is said.
        f.choose([&](SetupWorkholding& w) { w.jawOption = "Upside down"; });
        CHECK_THROWS_WITH(pose(), ContainsSubstring("has no option 'Upside down'"));
    }
    SECTION("an inside grip on stock with no bore says so") {
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = f.hardId;
            w.jawOption = "Reversed (ID)";
            w.grip = GripSide::Inside;
        });
        CHECK_THROWS_WITH(pose(), ContainsSubstring("needs the bore it grips"));
    }
    SECTION("soft jaws bored to fit, and the operation that bores them") {
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = f.softId;
            w.softBore = SoftBore{std::nullopt, 0.1, 12.0, 30.0};
        });
        const WorkholdingPose p = pose();
        REQUIRE(p.jaws);
        const JawPlacement& j = *p.jaws;
        REQUIRE(j.boreDiameter);
        CHECK(*j.boreDiameter == Approx(p.stockWidth + 0.1));
        // Bored clamping 30 on the step, then closed by half the clearance onto the stock.
        CHECK(50.0 + j.boringTravel - 22.5 == Approx(15.0));
        CHECK(j.travel == Approx(j.boringTravel - 0.05));
        // Each jaw is cut: less of it, and where the bore is, nothing.
        int cut = 0;
        for (const PosedPart& part : p.parts) {
            if (!part.cut) {
                continue;
            }
            ++cut;
            const cad::Model* whole = f.doc.modelData(part.sha256);
            const cad::Model* bored = posedPartModel(f.doc, part);
            REQUIRE(whole);
            REQUIRE(bored);
            const double taken = whole->info().volume - bored->info().volume;
            // The bore takes the segment of its circle beyond the flat face at 15, 12 deep.
            const double r = 0.5 * *j.boreDiameter;
            const double segment = r * r * std::acos(15.0 / r) - 15.0 * std::sqrt(r * r - 225.0);
            CHECK(taken == Approx(12.0 * segment).epsilon(0.03));
            CHECK(posedPartModel(f.doc, part) == bored); // made once
        }
        CHECK(cut == 3);
        // The bore's floor is where the work stops.
        const SoftJawBoring b = softJawBoring(f.doc, f.setup());
        CHECK(b.bore);
        CHECK(b.diameter == Approx(*j.boreDiameter));
        geom2d::Aabb2 before;
        for (const auto& r : b.before) {
            before.extend(r.bounds());
        }
        CHECK(before.min.y() == Approx(15.0).margin(0.6));
        CHECK(geom2d::totalArea(b.after) < geom2d::totalArea(b.before));
        // Generated: a turning operation on the jaws, in a bore, as deep as the bore.
        CancelToken cancel;
        NullProgress progress;
        Operation op;
        op.name = "Bore soft jaws";
        op.type = "turn_soft_jaws";
        op.parameters = Json::object();
        const Operation& turn = *std::find_if(
            f.setup().operations.begin(), f.setup().operations.end(),
            [](const Operation& o) { return o.type == "turn_finish" || o.type == "turn_rough"; });
        op.toolId = turn.toolId;
        op.presetId = turn.presetId;
        tooling::Tool boring = *f.doc.project().tools.findTool(*turn.toolId);
        ::ocam::test::edit(f.doc).modify("Op", [&](Project& pr) {
            pr.findSetup(f.setupId)->operations.insert(pr.findSetup(f.setupId)->operations.begin(),
                                                       op);
        });
        const toolpath::Toolpath tp = generateToolpath(f.doc, f.setup(), op, cancel, progress);
        CHECK_FALSE(tp.moves.empty());
        CHECK(std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("bores the soft jaws") != std::string::npos;
        }));
        // Down to the floor where there is jaw (outside its face at 15), and no further; past
        // the floor's inner edge the nose goes round it, in the air.
        // The programmed point is the imaginary tip, the nose's lowest point here; its centre is a
        // nose radius in from the tip's radius.
        const double rn = boring.insert.noseRadius;
        double deepest = 1e9;
        for (const toolpath::Move& m : tp.moves) {
            if (m.end.x() - rn > 15.0 + 1e-3) {
                deepest = std::min(deepest, m.end.z());
            }
        }
        CHECK(deepest == Approx(j.stopZ).margin(1e-3));
        // The simulation leaves it out of the work and the machine, and says so.
        SimulationOptions options;
        options.compare = false;
        const SetupSimulation sim = simulateSetup(f.doc, f.setupId, options, cancel, progress);
        CHECK(std::any_of(sim.warnings.begin(), sim.warnings.end(), [](const std::string& w) {
            return w.find("bores the soft jaws") != std::string::npos;
        }));
        CHECK(sim.operations.front().removedVolume == 0.0);
    }
    SECTION("no jaw set: the chuck's own jaws, as before") {
        const WorkholdingPose p = pose();
        CHECK_FALSE(p.jaws);
        CHECK(std::count_if(p.parts.begin(), p.parts.end(),
                            [](const PosedPart& x) { return !x.member.empty(); }) == 3);
    }
}

TEST_CASE("a jaw set's stock set in past its stop", "[document][workholding][jaws]") {
    // #265: the stock's held end out from the step's stop face (positive), against it (0), or in
    // past it (negative), deeper into the jaws and the chuck as far as they let it. The test
    // chuck's body (Z 0..60) has a bore of Ø40; the hard set's stop is 110 up its axis (the set's
    // seat, Z 60 in its own coordinates, on the master jaw's seat at Z 100), its jaws stand from
    // Z 100 to 140, gripping the bar with their inner faces.
    JawSetup f;
    f.choose([&](SetupWorkholding& w) { w.jawSet = f.hardId; });
    const auto pose = [&] {
        const auto p = setupWorkholdingPose(f.doc, f.setup());
        REQUIRE(p);
        REQUIRE(p->jaws);
        return *p;
    };
    // Where jaw 1 of the set is, along the axis (WCS Z), with the stock where it is.
    const auto jawZ = [](const WorkholdingPose& p) {
        const auto jaw1 = std::find_if(p.parts.begin(), p.parts.end(), [](const PosedPart& x) {
            return x.name.rfind("Jaw 1:", 0) == 0;
        });
        REQUIRE(jaw1 != p.parts.end());
        return jaw1->toWcs.translation().z();
    };
    const WorkholdingPose home = pose();
    const double stockBottom = home.jaws->stopZ; // the held end, against the stop
    const double bar = home.stockWidth;
    REQUIRE(bar < 40.0); // the shaft's bar, Ø32: through the body's bore

    SECTION("-10, 0 and +10: the jaws that far up or down the stock, gripping it still") {
        for (const double offset : {-10.0, 0.0, 10.0}) {
            CAPTURE(offset);
            f.choose([&](SetupWorkholding& w) { w.stopOffset = offset; });
            CHECK(f.doc.project().validate().empty());
            const WorkholdingPose p = pose();
            CHECK_FALSE(p.outOfReach);
            CHECK(p.refusal.empty());
            // The stock stays; the stop is `offset` below its held end, the jaws with it.
            CHECK(p.jaws->stopZ == Approx(stockBottom - offset));
            CHECK(jawZ(p) == Approx(jawZ(home) - offset));
            CHECK(p.jaws->gripDiameter == Approx(bar));
            CHECK(p.jaws->travel == Approx(home.jaws->travel));
            CHECK(p.jaws->heldEnd.z() - home.jaws->heldEnd.z() == Approx(offset));
        }
    }
    SECTION("a bar that fits through the chuck's bore goes in past its body") {
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -80.0; });
        const WorkholdingPose p = pose();
        CHECK_FALSE(p.outOfReach);
        CHECK(p.jaws->stopZ == Approx(stockBottom + 80.0));
    }
    SECTION("a bar too big for the bore stops on the chuck's body: refused past it") {
        // Ø42: 6 a side over the shaft's Ø30.
        ::ocam::test::edit(f.doc).modify(
            "Bigger bar", [&](Project& p) { p.findSetup(f.setupId)->stock.offsetSide = 6.0; });
        const double stop = pose().jaws->stopZ;
        REQUIRE(pose().stockWidth == Approx(42.0));
        // The body's face is 50 in from the stop (Z 60 against 110): as far as it goes.
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -50.0; });
        CHECK_FALSE(pose().outOfReach);
        CHECK(pose().jaws->stopZ == Approx(stop + 50.0));
        // 10 further is refused: said in the setup's pose, shown with the body marked.
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -60.0; });
        CHECK(f.doc.project().validate().empty()); // the shape decides, not the number
        const auto shown = shownWorkholdingPose(f.doc, f.setup());
        REQUIRE(shown);
        REQUIRE(shown->outOfReach);
        CHECK(shown->outOfReach->kind == WorkholdingReach::Kind::Depth);
        CHECK(shown->outOfReach->wanted == Approx(60.0));
        CHECK(shown->outOfReach->to == Approx(50.0).margin(0.01));
        CHECK(shown->outOfReach->by == "Body");
        for (const PosedPart& part : shown->parts) {
            CAPTURE(part.name);
            CHECK(part.outOfReach == (part.name == "Body"));
        }
        CHECK_THAT(reachMessage(*shown->outOfReach, LengthUnit::Millimeter),
                   Equals("the stock can't go 60.000 mm in past the jaws' stop: 'Body' is in its "
                          "way 50.000 mm in"));
        CHECK_THROWS_WITH(setupWorkholdingPose(f.doc, f.setup()),
                          StartsWith("the stock can't go 60.000 mm in past the jaws' stop"));
    }
    SECTION("a solid body: its face on a slice's boundary stops the bar") {
        // The body solid (R40, Z 0 to 60, no bore). The shaft's Ø32 bar 80 in has its held end
        // at Z 30, inside it: only the body's face (Z 60, square to the axis, 30 up the bar, on
        // the boundary of slice 300) is in its way, on its way in from 50 in.
        const auto file = std::filesystem::temp_directory_path() / "oxcam_solid_body.step";
        cad::revolvedAboutZ({{0.0, 0.0}, {0.0, 40.0}, {60.0, 40.0}, {60.0, 0.0}}).exportStep(file);
        CancelToken cancel;
        NullProgress progress;
        const Uuid solid = ::ocam::test::edit(f.doc).importModel(file, cancel, progress);
        std::filesystem::remove(file);
        ::ocam::test::edit(f.doc).modify("Solid body", [&](Project& p) {
            const std::string sha = p.findModel(solid)->sha256;
            for (WorkholdingPart& part : p.workholdings.front().parts) {
                if (part.name == "Body") {
                    part.sha256 = sha;
                }
            }
        });
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -50.0; });
        CHECK_FALSE(pose().outOfReach); // the bar's end against the face
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -80.0; });
        const auto shown = shownWorkholdingPose(f.doc, f.setup());
        REQUIRE(shown);
        REQUIRE(shown->outOfReach);
        CHECK(shown->outOfReach->by == "Body");
        CHECK(shown->outOfReach->to == Approx(50.0).margin(0.002));
    }
    SECTION("a shoulder of the stock beside the body's face, in one 0.1 mm slice") {
        // A bar Ø36 from its held end (project Z -20), Ø50 from its shoulder 40.05 up it (Z
        // 20.05) to Z 82: through the body's Ø40 bore, its shoulder stops on the body's face (Z 60
        // of the chuck, 50 in from the stop at 110). The face and the shoulder are told apart
        // where they are less than a slice apart, and how far in it can go is the shoulder's, not
        // where the face is along the stock.
        const auto file = std::filesystem::temp_directory_path() / "oxcam_shouldered_bar.step";
        cad::revolvedAboutZ(
            {{-20.0, 0.0}, {-20.0, 18.0}, {20.05, 18.0}, {20.05, 25.0}, {82.0, 25.0}, {82.0, 0.0}})
            .exportStep(file);
        CancelToken cancel;
        NullProgress progress;
        const Uuid shouldered = ::ocam::test::edit(f.doc).importModel(file, cancel, progress);
        std::filesystem::remove(file);
        ::ocam::test::edit(f.doc).modify("Shouldered bar", [&](Project& p) {
            Stock& stock = p.findSetup(f.setupId)->stock;
            stock.kind = StockKind::Model;
            stock.model = shouldered;
        });
        REQUIRE(pose().stockWidth == Approx(50.0).margin(0.01));
        // The face 40.02 up the stock, 0.03 below the shoulder: clear of it.
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -90.02; });
        CHECK_FALSE(pose().outOfReach);
        // 0.05 past the shoulder: the body is in its way; it goes 90.05 in, to the shoulder.
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -90.1; });
        const auto shown = shownWorkholdingPose(f.doc, f.setup());
        REQUIRE(shown);
        REQUIRE(shown->outOfReach);
        CHECK(shown->outOfReach->by == "Body");
        CHECK(shown->outOfReach->to == Approx(90.05).margin(0.002));
    }
    SECTION("the stock goes in from the stop: what it cannot pass on its way stops it") {
        // A bar Ø36 with a collar Ø50 at its held end (project Z -20 to -19), long enough to stay
        // in the jaws (to Z 160). The collar cannot go through the body's Ø40 bore: it meets the
        // body's face (Z 60) 50 in from the stop, wherever the bar ends up past it.
        const auto stockOf = [&](const std::vector<Vec2>& outline) {
            const auto file = std::filesystem::temp_directory_path() / "oxcam_collared_bar.step";
            cad::revolvedAboutZ(outline).exportStep(file);
            CancelToken cancel;
            NullProgress progress;
            const Uuid model = ::ocam::test::edit(f.doc).importModel(file, cancel, progress);
            std::filesystem::remove(file);
            ::ocam::test::edit(f.doc).modify("Collared bar", [&](Project& p) {
                Stock& stock = p.findSetup(f.setupId)->stock;
                stock.kind = StockKind::Model;
                stock.model = model;
            });
        };
        const auto refused = [&](double in) {
            f.choose([&](SetupWorkholding& w) { w.stopOffset = -in; });
            const auto shown = shownWorkholdingPose(f.doc, f.setup());
            REQUIRE(shown);
            REQUIRE(shown->outOfReach);
            CHECK(shown->outOfReach->kind == WorkholdingReach::Kind::Depth);
            CHECK(shown->outOfReach->by == "Body");
            CHECK(shown->outOfReach->to == Approx(50.0).margin(0.002));
        };
        // 115 in, the collar 5 below the body (Z -5), the bar in the bore clear of it.
        stockOf({{-20.0, 0.0},
                 {-20.0, 25.0},
                 {-19.0, 25.0},
                 {-19.0, 18.0},
                 {160.0, 18.0},
                 {160.0, 0.0}});
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -50.0; });
        CHECK_FALSE(pose().outOfReach); // the collar against the face
        refused(50.5);                  // the collar half in the face
        refused(115.0);                 // past the body, with nothing where it ends up
        // A second Ø50 band 150 up the bar (Z 130 to 140), in the bore 230 in. On its way in the
        // collar is in the body from 50 to 111 in, the band from 200 in, clear between: the first
        // is how far it goes, not where halving from 230 would land (between, then the band's).
        stockOf({{-20.0, 0.0},
                 {-20.0, 25.0},
                 {-19.0, 25.0},
                 {-19.0, 18.0},
                 {130.0, 18.0},
                 {130.0, 25.0},
                 {140.0, 25.0},
                 {140.0, 18.0},
                 {240.0, 18.0},
                 {240.0, 0.0}});
        refused(230.0);
    }
    SECTION("soft jaws: the bore's floor is a stop") {
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = f.softId;
            w.softBore = SoftBore{std::nullopt, 0.1, 12.0, 30.0};
            w.stopOffset = 2.0;
        });
        CHECK(f.doc.project().validate().empty());
        CHECK_NOTHROW(pose());
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -1.0; });
        std::string issues;
        for (const std::string& issue : f.doc.project().validate()) {
            issues += issue;
        }
        CHECK_THAT(issues, ContainsSubstring("cannot go in past the soft jaws' bore floor"));
        CHECK_THROWS_WITH(setupWorkholdingPose(f.doc, f.setup()),
                          ContainsSubstring("cannot go in past the soft jaws' bore floor"));
    }
}

TEST_CASE("a setup's workholding set up apart and taken back", "[document][workholding][jaws]") {
    // The workholding dialog edits a snapshot; OK takes the setup's workholding from it.
    JawSetup f;
    const Uuid chuckId = f.setup().workholding->templateId;
    REQUIRE(f.setup().workholding->jawSet != f.hardId);
    Document apart = f.doc.snapshot();
    ::ocam::test::edit(apart).modify("Choose", [&](Project& p) {
        SetupWorkholding& w = *p.findSetup(f.setupId)->workholding;
        w.jawSet = f.hardId;
        w.stopOffset = 3.0;
    });
    // A copy updated apart (from a library) comes too, with what other setups choose kept.
    auto package = apart.workholdingPackage(chuckId);
    REQUIRE(package);
    package->workholding.name = "Chuck (updated)";
    apart.updateWorkholding(*package, {});
    CHECK(apart.project().findWorkholding(chuckId)->name == "Chuck (updated)");
    WorkholdingPackage stranger = *package;
    stranger.workholding.id = Uuid::generate();
    CHECK_THROWS_WITH(apart.updateWorkholding(stranger, {}),
                      ContainsSubstring("not in the project"));
    // The document it came from is as it was until then.
    CHECK(f.doc.project().findWorkholding(chuckId)->name != "Chuck (updated)");

    f.doc.takeWorkholding(apart, f.setupId);
    CHECK(f.setup().workholding == apart.project().findSetup(f.setupId)->workholding);
    CHECK(f.setup().workholding->jawSet == f.hardId);
    CHECK(f.doc.project().findWorkholding(chuckId)->name == "Chuck (updated)");
    // Sets no setup uses are dropped; one step undoes it all.
    CHECK_FALSE(f.doc.project().findWorkholding(f.softId));
    REQUIRE(shownWorkholdingPose(f.doc, f.setup()));
    f.doc.undo();
    CHECK(f.setup().workholding->jawSet != f.hardId);
    CHECK(f.doc.project().findWorkholding(chuckId)->name != "Chuck (updated)");
}

TEST_CASE("step jaws turned either way on the master jaws", "[document][workholding][jaws]") {
    // A step jaw laid out as a user's was (placeholder shape, typed datums): 99.5 long from its
    // inner end (X 0) to its back (X 99.5), seated at its middle (X 49.75) on its bottom, its steps
    // rising outwards: step 1's face at X 0 (its work's end on the body face below the seat), step
    // 2's at X 43 (on step 1's tread, Z 28), step 3's at X 60 (on step 2's, Z 41), facing -X. As
    // modelled its steps face the axis (OD); turned round they face out (ID), and its back faces
    // the axis: the way it holds a bar across its full height.
    JawSetup f;
    const auto typed = [](const char* name, const Vec3& at, const Vec3& dir) {
        WorkholdingDatum d;
        d.name = name;
        d.kind = DatumKind::Typed;
        d.point = at;
        d.direction = dir;
        return d;
    };
    const std::vector<JawStep> steps{{"Step 1", "Step 1 face", "Body face"},
                                     {"Step 2", "Step 2 face", "Step 1 tread"},
                                     {"Step 3", "Step 3 face", "Step 2 tread"}};
    Uuid stepped;
    ::ocam::test::edit(f.doc).modify("Step jaws", [&](Project& p) {
        WorkholdingTemplate jaws = *p.findWorkholding(f.hardId);
        jaws.id = Uuid::generate();
        jaws.name = "Turnable step jaws (test)";
        jaws.datums = {typed("Seat", Vec3(49.75, 0, 0), Vec3::UnitZ()),
                       typed("Step 1 face", Vec3(0, 0, 14), -Vec3::UnitX()),
                       typed("Body face", Vec3(-10, 0, -1), Vec3::UnitZ()),
                       typed("Step 2 face", Vec3(43, 0, 34.5), -Vec3::UnitX()),
                       typed("Step 1 tread", Vec3(21.5, 0, 28), Vec3::UnitZ()),
                       typed("Step 3 face", Vec3(60, 0, 47.5), -Vec3::UnitX()),
                       typed("Step 2 tread", Vec3(51.5, 0, 41), Vec3::UnitZ()),
                       typed("Back face", Vec3(99.5, 0, 30), Vec3::UnitX()),
                       typed("Front", Vec3(80, 0, 54), Vec3::UnitZ())};
        std::vector<JawStep> reversed = steps;
        reversed.insert(reversed.begin(), {"Back", "Back face", "Body face"});
        jaws.jawSet->options = {{"OD", "Seat", -Vec3::UnitX(), steps},
                                {"Reversed", "Seat", Vec3::UnitX(), reversed}};
        stepped = jaws.id;
        p.workholdings.push_back(jaws);
    });
    REQUIRE(f.doc.project().validate().empty());
    const auto pose = [&] {
        const auto p = shownWorkholdingPose(f.doc, f.setup());
        REQUIRE(p);
        return *p;
    };
    // The test chuck's seat is 50 out from the axis at master jaw travel 0 (travel -23 to 40).
    const auto radiusOf = [&](const WorkholdingPose& p, const char* datum) {
        const PosedPart& jaw1 =
            *std::find_if(p.parts.begin(), p.parts.end(),
                          [](const PosedPart& x) { return x.name.rfind("Jaw 1:", 0) == 0; });
        const Vec3 at =
            jaw1.toWcs * datumAt(*f.doc.project().findWorkholding(stepped), datum, {}).point;
        return std::pair{at.head<2>().norm(), at.z()};
    };

    SECTION("as modelled, step 1 grips the bar, its end on the stop") {
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = stepped;
            w.jawOption = "OD";
        });
        const WorkholdingPose p = pose();
        REQUIRE(p.jaws);
        CHECK_FALSE(p.outOfReach);
        CHECK(p.refusal.empty());
        CHECK(p.jaws->step == "Step 1"); // Auto: the first that reaches
        const double r = 0.5 * p.stockWidth;
        CHECK(radiusOf(p, "Step 1 face").first == Approx(r));
        CHECK(radiusOf(p, "Body face").second == Approx(p.jaws->stopZ));
        // Step 2 cannot close to it: said, drawn as far as it goes.
        f.choose([&](SetupWorkholding& w) { w.step = "Step 2"; });
        const WorkholdingPose two = pose();
        REQUIRE(two.outOfReach);
        CHECK(two.outOfReach->step == "Step 2");
        CHECK(two.outOfReach->from == Approx(2.0 * (50.0 - 49.75 + 43.0 - 23.0)));
        CHECK_THROWS_WITH(setupWorkholdingPose(f.doc, f.setup()),
                          StartsWith("the jaws can't reach \u00d8"));
    }
    SECTION("the stock stood out from the stop") {
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = stepped;
            w.jawOption = "OD";
        });
        const double against = pose().jaws->stopZ;
        f.choose([&](SetupWorkholding& w) { w.stopOffset = 12.0; });
        const WorkholdingPose p = pose();
        REQUIRE(p.jaws);
        CHECK_FALSE(p.outOfReach);
        CHECK(p.jaws->step == "Step 1");
        // The jaws 12 further down the stock, still gripping it, its end 12 out from the stop.
        CHECK(p.jaws->stopZ == Approx(against - 12.0));
        CHECK(radiusOf(p, "Body face").second == Approx(p.jaws->stopZ));
        CHECK(radiusOf(p, "Step 1 face").first == Approx(0.5 * p.stockWidth));
        // In past the stop (#265): the jaws 1 further up the stock.
        f.choose([&](SetupWorkholding& w) { w.stopOffset = -1.0; });
        CHECK(f.doc.project().validate().empty());
        const WorkholdingPose in = pose();
        REQUIRE(in.jaws);
        CHECK(in.jaws->stopZ == Approx(against + 1.0));
        CHECK(radiusOf(in, "Body face").second == Approx(in.jaws->stopZ));
    }
    SECTION("Auto takes the step that reaches") {
        // A bar step 1 cannot reach (its face goes out to 40.25 at most), step 2 can.
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = stepped;
            w.jawOption = "OD";
            w.jaws = JawSetting::Opening;
            w.opening = 120.0;
        });
        const WorkholdingPose p = pose();
        REQUIRE(p.jaws);
        CHECK_FALSE(p.outOfReach);
        CHECK(p.jaws->step == "Step 2");
        CHECK(radiusOf(p, "Step 2 face").first == Approx(60.0));
        CHECK(radiusOf(p, "Step 1 tread").second == Approx(p.jaws->stopZ));
    }
    SECTION("turned round, its back grips the bar, its steps a bore") {
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = stepped;
            w.jawOption = "Reversed";
        });
        const WorkholdingPose p = pose();
        REQUIRE(p.jaws);
        CHECK_FALSE(p.outOfReach);
        CHECK(p.jaws->step == "Back");
        CHECK(radiusOf(p, "Back face").first == Approx(0.5 * p.stockWidth));
        // Turned round, the steps face out: step 1's at 50 + 49.75 + travel, a bore.
        f.choose([&](SetupWorkholding& w) {
            w.grip = GripSide::Inside;
            w.jaws = JawSetting::Opening;
            w.opening = 220.0;
        });
        const WorkholdingPose bore = pose();
        REQUIRE(bore.jaws);
        CHECK_FALSE(bore.outOfReach);
        CHECK(bore.jaws->step == "Step 1");
        CHECK(radiusOf(bore, "Step 1 face").first == Approx(110.0));
    }
    SECTION("an entry with no step that grips that way: drawn where it stands, and said") {
        ::ocam::test::edit(f.doc).modify("No back", [&](Project& p) {
            for (WorkholdingTemplate& t : p.workholdings) {
                if (t.id == stepped) {
                    t.jawSet->options[1].steps.erase(t.jawSet->options[1].steps.begin());
                }
            }
        });
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = stepped;
            w.jawOption = "Reversed";
        });
        CHECK_THROWS_WITH(setupWorkholdingPose(f.doc, f.setup()),
                          ContainsSubstring("has no step that grips an outside diameter (OD)"));
        const WorkholdingPose p = pose();
        CHECK_THAT(p.refusal, ContainsSubstring("Turnable step jaws (test) (Reversed)"));
        REQUIRE(p.jaws);
        int drawn = 0;
        for (const PosedPart& part : p.parts) {
            if (part.name.find(": ") != std::string::npos) {
                CHECK(part.outOfReach);
                ++drawn;
            }
        }
        CHECK(drawn == 3);
    }
}

TEST_CASE("turning keeps clear of the chuck", "[document][workholding][chuck]") {
    using namespace fixtures::chuck;
    Document doc = Document::open(kFixtures / "chuck_project.ocam");
    const Setup& setup = doc.project().setups.front();
    REQUIRE(setup.workholding);
    CancelToken cancel;
    NullProgress progress;
    // The jaw front 10 mm behind the part's back end (Z -80): every operation generates, and
    // none comes nearer the jaws than the clearance.
    const double jawFront = -105 + kGripLength;
    const auto bodies = latheBodies(doc, setup, 0.0);
    REQUIRE(bodies.size() == 4);
    for (const Operation& op : setup.operations) {
        const toolpath::Toolpath tp = generateToolpath(doc, setup, op, cancel, progress);
        if (op.type == "turn_rough" || op.type == "turn_finish") {
            for (const toolpath::Move& m : tp.moves) {
                CHECK(m.end.z() > jawFront + setup.fixtureClearance - 1e-6);
            }
        }
        const tooling::Tool& tool = *doc.project().tools.findTool(*op.toolId);
        const auto side =
            tp.tipQuadrant == 2 ? tooling::TurningSide::Inside : tooling::TurningSide::Outside;
        CHECK(sim::checkTurningFixtures(tp, tooling::turningShape(tool, side).outline, bodies)
                  .empty());
    }
    SimulationOptions options;
    options.compare = false;
    const SetupSimulation sim = simulateSetup(doc, setup.id, options, cancel, progress);
    CHECK_FALSE(sim.hasErrors());
    CHECK(sim.fixtureCollisionCount() == 0);

    // Gripped 27 mm deep the jaws cover the part's back end: roughing and finishing stop in front
    // of them (and say so), parting off there is refused, naming the jaws it cuts into.
    ::ocam::test::edit(doc).modify(
        "Grip it deeper", [](Project& p) { p.setups.front().workholding->gripDepth = 27.0; });
    const Setup& deep = doc.project().setups.front();
    for (const Operation& op : deep.operations) {
        if (op.type == "turn_rough" || op.type == "turn_finish") {
            const toolpath::Toolpath tp = generateToolpath(doc, deep, op, cancel, progress);
            for (const toolpath::Move& m : tp.moves) {
                CHECK(m.end.z() > -78.0 + deep.fixtureClearance - 1e-6);
            }
            CHECK(std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& s) {
                return s.find("not turned") != std::string::npos;
            }));
        } else if (op.type == "turn_partoff") {
            CHECK_THROWS_WITH(generateToolpath(doc, deep, op, cancel, progress),
                              ContainsSubstring("insert touches or cuts into") &&
                                  ContainsSubstring("'Jaw 1'") &&
                                  !ContainsSubstring("fixture clearance"));
        }
    }
}

TEST_CASE("soft jaws grip the stock over the depth bored", "[document][workholding][jaws]") {
    JawSetup f;
    CancelToken cancel;
    NullProgress progress;
    // The bored part upside down: its Ø30 shoulder (20 long) at the bottom, its Ø40 body above.
    const Uuid stockId =
        ::ocam::test::edit(f.doc).importModel(kFixtures / "bored.step", cancel, progress);
    ::ocam::test::edit(f.doc).modify("Stock", [&](Project& p) {
        Setup& s = *p.findSetup(f.setupId);
        s.wcs.origin = Vec3::Zero();
        s.wcs.zAxis = -Vec3::UnitZ();
        s.wcs.xAxis = Vec3::UnitX();
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = stockId;
    });
    using fixtures::bored::kOuterDiameter;
    using fixtures::bored::kShoulderDiameter;
    // The chuck's grip length (15) is not what is in soft jaws: the bore's depth is, less how far
    // the stock stands out from its floor.
    for (const auto& [depth, standOut, diameter] :
         {std::tuple{12.0, 0.0, kShoulderDiameter}, std::tuple{30.0, 0.0, kOuterDiameter},
          std::tuple{30.0, 15.0, kShoulderDiameter}}) {
        INFO(depth << " deep, standing " << standOut << " out");
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = f.softId;
            w.stopOffset = standOut;
            w.softBore = SoftBore{std::nullopt, 0.0, depth, 30.0};
        });
        const auto p = setupWorkholdingPose(f.doc, f.setup());
        REQUIRE(p);
        REQUIRE(p->jaws);
        REQUIRE(p->jaws->boreDiameter);
        CHECK_THAT(*p->jaws->boreDiameter, WithinAbs(diameter, 0.02));
    }
}

TEST_CASE("soft jaws grip a lathe's carried-over stock over the depth bored",
          "[document][workholding][jaws]") {
    JawSetup f;
    // A second side carrying over what the first left (DL-0044), flipped: the shaft's turned
    // front end in the jaws, its Ø20 (30 long) at the bottom, its Ø30 above.
    ::ocam::test::edit(f.doc).modify("Second side", [&](Project& p) {
        Setup two = *p.findSetup(f.setupId);
        two.id = Uuid::generate();
        two.name = "Second side";
        two.operations.clear();
        two.stock.kind = StockKind::FromSetup;
        two.stock.sourceSetup = f.setupId;
        two.wcs.origin -= 80.0 * two.wcs.zAxis;
        two.wcs.zAxis = -two.wcs.zAxis;
        p.setups.push_back(two);
        f.setupId = two.id;
    });
    using fixtures::shaft::kMajorDiameter;
    using fixtures::shaft::kMinorDiameter;
    // The chuck's grip length (15) would close on the Ø20 alone: in soft jaws it is the bore's
    // depth, less how far the stock stands out from its floor.
    for (const auto& [depth, standOut, diameter] :
         {std::tuple{40.0, 0.0, kMajorDiameter}, std::tuple{40.0, 15.0, kMinorDiameter},
          std::tuple{12.0, 0.0, kMinorDiameter}}) {
        INFO(depth << " deep, standing " << standOut << " out");
        f.choose([&](SetupWorkholding& w) {
            w.jawSet = f.softId;
            w.stopOffset = standOut;
            w.softBore = SoftBore{std::nullopt, 0.0, depth, 40.0};
        });
        const auto p = setupWorkholdingPose(f.doc, f.setup());
        REQUIRE(p);
        REQUIRE(p->jaws);
        REQUIRE(p->jaws->boreDiameter);
        CHECK_THAT(*p->jaws->boreDiameter, WithinAbs(diameter, 0.05));
    }
}

TEST_CASE("a chuck on a mill grips the stock where it is held", "[document][workholding][chuck]") {
    using namespace fixtures::chuck;
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(kFixtures / "chuck_project.ocam");
    // The bored part as the stock, upside down in the WCS: its Ø30 shoulder (20 long) at the
    // bottom, in the jaws, and its Ø40 body above (Z -40..0).
    const Uuid stockId =
        ::ocam::test::edit(doc).importModel(kFixtures / "bored.step", cancel, progress);
    const auto hold = [&](const char* machine, std::optional<double> grip) {
        ::ocam::test::edit(doc).modify("Hold it", [&](Project& p) {
            Setup& s = p.setups.front();
            s.machine = machine;
            s.wcs.origin = Vec3::Zero();
            s.wcs.zAxis = -Vec3::UnitZ();
            s.wcs.xAxis = Vec3::UnitX();
            // A mill's workholding stands along the stock's axes (DL-0103); a lathe has none.
            s.stockAxes = StockAxes{Vec3::UnitX(), -Vec3::UnitZ(), std::nullopt};
            s.stock = Stock{};
            s.stock.kind = StockKind::Model;
            s.stock.model = stockId;
            s.workholding->gripDepth = grip;
        });
        const auto pose = setupWorkholdingPose(doc, doc.project().setups.front());
        REQUIRE(pose);
        return *pose;
    };
    using fixtures::bored::kLength;
    // The stock model's mesh is within 0.01 mm of its surface.
    constexpr double kMesh = 0.02;
    for (const char* machine : {"generic-3axis-vmc", "generic-2axis-lathe"}) {
        INFO(machine);
        // 15 mm in the jaws: on the shoulder, not on the body's Ø40; on the axis, standing up.
        const WorkholdingPose pose = hold(machine, std::nullopt);
        CHECK_THAT(pose.opening, WithinAbs(fixtures::bored::kShoulderDiameter, kMesh));
        CHECK(near(pose.templateToWcs * Vec3(0, 0, kJawFront), Vec3(0, 0, -kLength + kGripLength),
                   kMesh));
        CHECK(near(pose.templateToWcs.linear() * Vec3::UnitZ(), Vec3::UnitZ()));
        // 30 mm in: past the shoulder, on the body.
        const WorkholdingPose deep = hold(machine, 30.0);
        CHECK_THAT(deep.opening, WithinAbs(fixtures::bored::kOuterDiameter, kMesh));
        CHECK(near(deep.templateToWcs * Vec3(0, 0, kJawFront), Vec3(0, 0, -kLength + 30.0), kMesh));
    }
}

TEST_CASE("a workholding's up along any WCS axis: the holding frame and the pose",
          "[document][workholding][chuck]") {
    using namespace fixtures::chuck;
    // The holding frame: Z along up, right-handed, X along WCS X (WCS Y when up lies along X).
    for (int i = 0; i < 6; ++i) {
        const Vec3 up = modelAxis(i);
        const Mat3 f = holdingFrame(up);
        CHECK(near(f.col(2), up));
        CHECK(f.determinant() == Approx(1.0));
        CHECK((f.transpose() * f).isIdentity(1e-12));
        CHECK(near(f.col(0), std::abs(up.x()) > 0.5 ? Vec3(Vec3::UnitY()) : Vec3(Vec3::UnitX())));
    }
    CHECK(holdingFrame(Vec3::UnitZ()).isIdentity(1e-12));
    CHECK_THROWS_WITH(holdingFrame(Vec3(1, 0, 1).normalized()),
                      ContainsSubstring("must lie along a WCS axis"));
    // A face snaps to the axis it is within 3 degrees of.
    CHECK(near(*snappedWcsAxis(Vec3(1, 0.02, 0)), Vec3::UnitX()));
    CHECK_FALSE(snappedWcsAxis(Vec3(1, 0.2, 0)));

    // The chuck and the collet posed along each axis are the upright pose turned onto it.
    for (const char* file : {"chuck.ocamhold", "collet.ocamhold"}) {
        INFO(file);
        const WorkholdingTemplate w = fixture(file).workholding;
        const double d = std::string(file) == "chuck.ocamhold" ? 32.0 : 20.0;
        SetupWorkholding placement;
        placement.templateId = w.id;
        const WorkholdingPose upright = poseWorkholding(w, placement, bar(d));
        for (int i = 0; i < 6; ++i) {
            INFO(modelDirectionText(modelAxis(i)));
            Transform3 turn = Transform3::Identity();
            turn.linear() = holdingFrame(modelAxis(i));
            placement.up = modelAxis(i);
            const WorkholdingPose pose =
                poseWorkholding(w, placement, geom3d::transformed(bar(d), turn));
            CHECK_THAT(pose.opening, WithinAbs(upright.opening, 1e-9));
            CHECK(pose.templateToWcs.isApprox(turn * upright.templateToWcs, 1e-9));
            CHECK(near(pose.mount, turn * upright.mount));
            REQUIRE(pose.parts.size() == upright.parts.size());
            for (std::size_t k = 0; k < pose.parts.size(); ++k) {
                CHECK(pose.parts[k].toWcs.isApprox(turn * upright.parts[k].toWcs, 1e-9));
            }
        }
    }

    // On a 4th axis's faceplate, out of it along +X: a Ø32 bar along WCS X from X -105, held on
    // the axis with the jaw front 15 mm along it, the first jaw towards +Y (turned 90: +Z).
    const WorkholdingTemplate w = fixture("chuck.ocamhold").workholding;
    SetupWorkholding placement;
    placement.templateId = w.id;
    placement.up = Vec3::UnitX();
    const geom3d::Aabb3 alongX{Vec3(-105, -16, -16), Vec3(1, 16, 16)};
    const WorkholdingPose pose = poseWorkholding(w, placement, alongX);
    CHECK_THAT(pose.opening, WithinAbs(32.0, 1e-9));
    CHECK(near(pose.templateToWcs * Vec3(0, 0, kJawFront), Vec3(-105 + kGripLength, 0, 0)));
    CHECK(near(pose.templateToWcs.linear() * Vec3::UnitZ(), Vec3::UnitX()));
    CHECK(near(partOn(pose, "Jaw 1").toWcs * Vec3(kGripRadius, 0, kJawFront),
               Vec3(-105 + kGripLength, 16, 0)));
    placement.rotation = 90;
    CHECK(near(partOn(poseWorkholding(w, placement, alongX), "Jaw 1").toWcs *
                   Vec3(kGripRadius, 0, kJawFront),
               Vec3(-105 + kGripLength, 0, 16)));
    // Its front towards -X (the rotary head on the right): it holds the bar's other end.
    placement.rotation = 0;
    placement.up = -Vec3::UnitX();
    const WorkholdingPose other = poseWorkholding(w, placement, alongX);
    CHECK(near(other.templateToWcs * Vec3(0, 0, kJawFront), Vec3(1 - kGripLength, 0, 0)));
    CHECK(near(other.templateToWcs.linear() * Vec3::UnitZ(), -Vec3::UnitX()));
    // Not along an axis: refused.
    placement.up = Vec3(1, 1, 0).normalized();
    CHECK_THROWS_WITH(poseWorkholding(w, placement, alongX),
                      ContainsSubstring("must lie along a WCS axis"));
}

TEST_CASE("the WCS turns without moving the stock, the chuck or the placement",
          "[document][workholding][chuck][wcs][tree]") {
    CancelToken cancel;
    NullProgress progress;
    // DL-0103. The rotary shaft's bar along X in a chuck facing +X, 60 mm longer at its held end
    // only, mounted on the machine by the middle of the stock's -X end.
    Document doc = Document::open(kFixtures / "rotary_project.ocam");
    const Uuid setupId = doc.project().setups.front().id;
    const WorkholdingPackage chuck = fixture("chuck.ocamhold");
    doc.useWorkholding(chuck, importWorkholdingBodies(chuck, cancel, progress), setupId);
    const auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(setupId);
    };
    const auto change = [&](const std::function<void(Setup&)>& edit) {
        ::ocam::test::edit(doc).modify("Change it",
                                       [&](Project& p) { edit(*p.findSetup(setupId)); });
    };
    const machine::Machine& machine = machineFor(doc.project(), setup());
    change([&](Setup& s) {
        s.workholding->up = Vec3::UnitX();
        s.stock.length = fixtures::rotary::kLength + 60.0;
        s.stock.position[0].offset -= 30.0;
        SetupPlacement placement = placementOf(s, machine);
        placement.mountPoint = MountPoint::StockBox;
        placement.mountBox = {0, 1, 1};
        placement.rotation = Vec3(0.0, 0.0, 180.0);
        s.placement = placement;
        WcsOrigin origin;
        origin.from = OriginFrom::StockBox;
        origin.box = {0, 1, 2};
        origin.offset = Vec3(2.0, 0.0, 0.0);
        s.originFrom = origin;
    });
    // A mill setup read from a file of an earlier version: the stock along the WCS it had.
    REQUIRE(setup().stockAxes);
    CHECK(near(setup().stockAxes->x, Vec3::UnitX()));
    CHECK(near(setup().stockAxes->z, Vec3::UnitZ()));

    struct Work {
        StockShape stock;
        std::vector<Transform3> parts; // project frame
        Transform3 onMachine;          // project -> machine
        Vec3 origin;
    };
    const auto work = [&] {
        Work out;
        out.stock = *doc.stockShape(setupId);
        const WorkholdingPose pose = *setupWorkholdingPose(doc, setup());
        for (const PosedPart& part : pose.parts) {
            out.parts.push_back(setup().wcs.toParent() * part.toWcs);
        }
        const Setup placed = withPlacedWorkholding(doc, setup());
        out.onMachine = projectOnMachine(placed, *placed.placement);
        out.origin = setup().wcs.origin;
        return out;
    };
    const auto same = [](const Work& a, const Work& b) {
        if (!(a.stock == b.stock) || a.parts.size() != b.parts.size() ||
            !a.onMachine.isApprox(b.onMachine, 1e-9) || !near(a.origin, b.origin, 1e-9)) {
            return false;
        }
        for (std::size_t i = 0; i < a.parts.size(); ++i) {
            if (!a.parts[i].isApprox(b.parts[i], 1e-9)) {
                return false;
            }
        }
        return true;
    };
    const Work before = work();
    REQUIRE_FALSE(before.parts.empty());

    // X flipped (the setup page's Flip): the WCS points the other way, and nothing has moved. Its
    // origin is the same point of the stock, named again along the new axes.
    const Frame wcs = setup().wcs.normalized();
    WcsOrientation flipped;
    flipped.mode = OrientationMode::XZ;
    flipped.first = AxisPick{"the bar", std::nullopt, wcs.xAxis, true};
    flipped.z = AxisPick{"up", std::nullopt, wcs.zAxis, false};
    change([&](Setup& s) { setOrientation(s, flipped); });
    CHECK(near(setup().wcs.normalized().xAxis, -wcs.xAxis));
    CHECK(near(setup().wcs.normalized().yAxis(), -wcs.yAxis()));
    CHECK(near(setup().wcs.normalized().zAxis, wcs.zAxis));
    CHECK(same(work(), before));
    CHECK(setup().originFrom->box == std::array<int, 3>{2, 1, 2});
    CHECK(near(setup().originFrom->offset, Vec3(-2.0, 0.0, 0.0)));
    CHECK(near(setup().stockAxes->x, Vec3::UnitX()));

    // Z along the bar and X up: a quarter turn, and still nothing has moved.
    WcsOrientation tilted;
    tilted.mode = OrientationMode::XZ;
    tilted.first = AxisPick{"up", std::nullopt, wcs.zAxis, false};
    tilted.z = AxisPick{"the bar", std::nullopt, wcs.xAxis, false};
    change([&](Setup& s) { setOrientation(s, tilted); });
    CHECK(near(setup().wcs.normalized().zAxis, wcs.xAxis));
    CHECK(same(work(), before));

    // It is saved and read with its stock axes.
    const Project back = projectFromJson(toJson(doc.project()));
    CHECK(back.findSetup(setupId)->stockAxes == setup().stockAxes);

    // The stock turned end for end on the part: the chuck goes with it (the extra 60 mm and the
    // jaws are at the part's other end), and both stay as they were on the machine: the placement
    // turns the part back in them.
    const Mat3 stockOnMachine = before.onMachine.linear() * stockAxesOf(setup());
    change([](Setup& s) { s.stockAxes = StockAxes{-Vec3::UnitX(), Vec3::UnitZ(), std::nullopt}; });
    const Work turned = work();
    CHECK_FALSE(turned.stock == before.stock);
    CHECK_THAT(turned.stock.axis.x(), WithinAbs(-1.0, 1e-12));
    CHECK_THAT(turned.stock.base.x(), WithinAbs(fixtures::rotary::kLength + 60.0, 1e-9));
    CHECK((turned.onMachine.linear() * stockAxesOf(setup())).isApprox(stockOnMachine, 1e-9));
    CHECK((turned.onMachine.linear() * turned.parts.front().linear())
              .isApprox(before.onMachine.linear() * before.parts.front().linear(), 1e-9));
    // The WCS was set by picks on the part: it stays on the part.
    CHECK(near(setup().wcs.normalized().zAxis, wcs.xAxis));
}

TEST_CASE("a chuck on a 4th axis turns with A, and wrapped toolpaths keep clear of it",
          "[document][workholding][chuck][wrap]") {
    using namespace fixtures::chuck;
    CancelToken cancel;
    NullProgress progress;
    // The rotary shaft's Ø40 bar on the A axis (WCS X) from X 0 to 80, its ring groove at X 8..16.
    Document doc = Document::open(kFixtures / "rotary_project.ocam");
    const Uuid setupId = doc.project().setups.front().id;
    const WorkholdingPackage chuck = fixture("chuck.ocamhold");
    doc.useWorkholding(chuck, importWorkholdingBodies(chuck, cancel, progress), setupId);
    const auto change = [&](const std::function<void(Setup&)>& edit) {
        ::ocam::test::edit(doc).modify("Change it",
                                       [&](Project& p) { edit(*p.findSetup(setupId)); });
        return *doc.project().findSetup(setupId);
    };
    // On the faceplate, out of it along +X: it grips the bar's end, X 0..15, on the A axis.
    Setup setup = change([](Setup& s) { s.workholding->up = Vec3::UnitX(); });
    REQUIRE(doc.project().findSetup(setupId)->machine == "generic-4axis-vmc");
    const auto pose = setupWorkholdingPose(doc, setup);
    REQUIRE(pose);
    constexpr double kMesh = 0.05; // the stock's mesh
    CHECK_THAT(pose->opening, WithinAbs(fixtures::rotary::kDiameter, kMesh));
    CHECK(near(pose->templateToWcs * Vec3(0, 0, kJawFront), Vec3(kGripLength, 0, 0), kMesh));
    CHECK(near(pose->templateToWcs.linear() * Vec3::UnitZ(), Vec3::UnitX()));
    CHECK(pose->warnings.empty());

    // The jaws cover the ring groove: the wrapped pocket cannot go around them. It is generated
    // with the places where it runs into them kept (DL-0106), not refused, and is not posted.
    const Operation op = setup.operations.front();
    REQUIRE(op.type == "rotary_pocket");
    {
        const toolpath::Toolpath into = generateToolpath(doc, setup, op, cancel, progress);
        CHECK_FALSE(into.moves.empty());
        REQUIRE_FALSE(into.fixtureHits.empty());
        CHECK(into.hasFixtureContact());
        for (const toolpath::FixtureHit& h : into.fixtureHits) {
            CHECK(h.firstMove <= h.lastMove);
            CHECK(h.lastMove < into.moves.size());
            CHECK(h.clearance == setup.fixtureClearance);
            CHECK((h.contact ? h.distance == 0.0 : h.distance < h.clearance));
            // On the 4th axis: the angle A turns to, the tip on the bar's length.
            CHECK(h.rotary == "A");
            CHECK(h.angle >= 0.0);
            CHECK(h.angle < 360.0);
            CHECK(h.tip.x() > -kGripLength - 30.0);
            CHECK(h.tip.x() < fixtures::rotary::kLength + 30.0);
        }
        // Said in the display unit, by the place on the axis, contacts first, with the fixes for
        // a contact (not lowering the clearance).
        const std::vector<std::string> said =
            fixtureHitMessages(into.fixtureHits, LengthUnit::Inch);
        REQUIRE_FALSE(said.empty());
        CHECK_THAT(said.front(), ContainsSubstring("touch") && ContainsSubstring(" into '") &&
                                     ContainsSubstring(" in") && ContainsSubstring("at A ") &&
                                     ContainsSubstring("range along the rotary axis"));
        CHECK_THAT(said.front(), !ContainsSubstring("lower the setup's fixture clearance") &&
                                     !ContainsSubstring(" mm"));
        CHECK_THAT(fixtureHitLine(into.fixtureHits.front(), LengthUnit::Millimeter),
                   ContainsSubstring(" into '") && ContainsSubstring(" mm"));
        // The cache keeps them: a toolpath read back has the same hits.
        CHECK(toolpath::toolpathFromJson(toolpath::toJson(into)).fixtureHits.size() ==
              into.fixtureHits.size());
        // A contact is not posted: the program is refused, naming the operation.
        const PostOutput out =
            postSetup(doc, setupId, machineFor(doc.project(), setup), cancel, progress);
        REQUIRE_FALSE(out.ok());
        CHECK_THAT(out.errors.front(), ContainsSubstring("'" + op.name + "' is not posted") &&
                                           ContainsSubstring("touch") &&
                                           ContainsSubstring(" into '"));

        // Collision detection (DL-0114). Fail: refused, as before the places were kept.
        Operation failing = op;
        failing.parameters["collision_detection"] = "fail";
        CHECK_THROWS_WITH(generateToolpath(doc, setup, failing, cancel, progress),
                          ContainsSubstring(" the workholding at move "));
        // Disabled: the same moves, no places; posted with nothing said of collisions.
        Operation unchecked = op;
        unchecked.parameters["collision_detection"] = "disabled";
        const toolpath::Toolpath free = generateToolpath(doc, setup, unchecked, cancel, progress);
        CHECK(free.moves == into.moves);
        CHECK(free.fixtureHits.empty());
        ::ocam::test::edit(doc).modify("disabled", [&](Project& p) {
            p.findSetup(setupId)->operations.front().parameters["collision_detection"] = "disabled";
        });
        const PostOutput posted =
            postSetup(doc, setupId, machineFor(doc.project(), setup), cancel, progress);
        CHECK(posted.ok());
        CHECK(std::none_of(posted.warnings.begin(), posted.warnings.end(),
                           [](const std::string& w) { return w.find("ollision") != w.npos; }));
        ::ocam::test::edit(doc).modify("default", [&](Project& p) {
            p.findSetup(setupId)->operations.front().parameters.erase("collision_detection");
        });
    }

    // A bar 60 mm longer, held by the extra: the jaw front 45 mm behind the part. The pocket
    // generates, and the simulation finds nothing of the tool on the chuck as A turns.
    setup = change([](Setup& s) {
        s.stock.length = fixtures::rotary::kLength + 60.0;
        s.stock.position[0].offset -= 30.0;
    });
    const auto held = setupWorkholdingPose(doc, setup);
    REQUIRE(held);
    CHECK(near(held->templateToWcs * Vec3(0, 0, kJawFront), Vec3(-60 + kGripLength, 0, 0), kMesh));
    const toolpath::Toolpath tp = generateToolpath(doc, setup, op, cancel, progress);
    CHECK_FALSE(tp.moves.empty());
    CHECK(tp.fixtureHits.empty());
    SimulationOptions options;
    options.compare = false;
    const SetupSimulation sim = simulateSetup(doc, setupId, options, cancel, progress);
    CHECK_FALSE(sim.hasErrors());
    {
        // A fixture clearance wider than the way to the jaws: the same moves, the places closer
        // than it kept, none of them a contact; it is posted, and the post says so.
        const double clearance = setup.fixtureClearance;
        setup = change([](Setup& s) { s.fixtureClearance = 60.0; });
        const toolpath::Toolpath near = generateToolpath(doc, setup, op, cancel, progress);
        CHECK(near.moves == tp.moves);
        REQUIRE_FALSE(near.fixtureHits.empty());
        CHECK_FALSE(near.hasFixtureContact());
        for (const toolpath::FixtureHit& h : near.fixtureHits) {
            CHECK_FALSE(h.contact);
            CHECK(h.distance > 0.0);
            CHECK(h.distance < 60.0);
        }
        const std::vector<std::string> said =
            fixtureHitMessages(near.fixtureHits, LengthUnit::Inch);
        REQUIRE(said.size() == 1);
        CHECK_THAT(said.front(), ContainsSubstring(" within ") &&
                                     ContainsSubstring("fixture clearance is 2.362 in") &&
                                     ContainsSubstring("lower the setup's fixture clearance"));
        const PostOutput out =
            postSetup(doc, setupId, machineFor(doc.project(), setup), cancel, progress);
        REQUIRE(out.ok());
        CHECK(std::any_of(out.warnings.begin(), out.warnings.end(), [&](const std::string& w) {
            return w.find(op.name + ": ") == 0 && w.find("fixture clearance") != std::string::npos;
        }));
        setup = change([clearance](Setup& s) { s.fixtureClearance = clearance; });
    }
    CHECK(sim.fixtureCollisionCount() == 0);

    // The bar 2 mm off the A axis: the chuck does not turn it about its own axis, and says so.
    setup = change([](Setup& s) { s.stock.position[1].offset = 2.0; });
    const auto off = setupWorkholdingPose(doc, setup);
    REQUIRE(off);
    REQUIRE(off->warnings.size() == 1);
    CHECK_THAT(off->warnings.front(), ContainsSubstring("2.000 mm off the A axis"));
    // It stands on the A axis (DL-0127: a dovetail there is centred on its mount axis).
    CHECK(onRotaryMount(doc.project(), setup));
    // Standing on the table (its axis across A), it is not on A's line and nothing is said. (Its
    // first jaw along Y, closing on the bar's Ø40, not its length.)
    setup = change([](Setup& s) {
        s.workholding->up = Vec3::UnitZ();
        s.workholding->rotation = 90;
    });
    const auto standing = setupWorkholdingPose(doc, setup);
    REQUIRE(standing);
    CHECK(standing->warnings.empty());
    CHECK_FALSE(onRotaryMount(doc.project(), setup));
}
TEST_CASE("a blank without its slot: the bottom is the bottom, the slot's floor is gone",
          "[document][workholding][dovetail]") {
    using T = cad::SubShapeType;
    using Kind = cad::SubShapeGeometry::Kind;
    // A straight tenon as wide as the stock: the slot has a floor of its own, nearer the
    // middle of the new bottom than the old bottom's own middle is.
    DovetailTenon t;
    t.width = 60.0;
    t.depth = 5.0;
    t.angleA = t.angleB = degToRad(90.0);
    t.slotWidth = 18.0;
    t.slotOffsets = {0.0};
    const Vec3 size(60.0, 20.0, 25.0);
    const cad::Model before = dovetailBlank(t, size);
    t.slotOffsets.clear();
    const cad::Model after = dovetailBlank(t, size);
    const SubShapeMap map = sharedSubShapes(before, after);
    int bottoms = 0;
    int floors = 0;
    for (int i = 1; i <= cad::subShapeCount(before, T::Face); ++i) {
        const cad::SubShapeGeometry g = cad::subShapeGeometry(before, T::Face, i);
        if (g.kind != Kind::Plane || !near(g.direction, -Vec3::UnitZ())) {
            continue;
        }
        const int to = map.of(T::Face, i);
        if (std::abs(g.point.z()) < 1e-9) {
            ++bottoms;
            REQUIRE(to > 0);
            const cad::SubShapeGeometry now = cad::subShapeGeometry(after, T::Face, to);
            CHECK(near(now.direction, -Vec3::UnitZ()));
            CHECK(std::abs(now.point.z()) < 1e-9);
        } else {
            ++floors;
            CHECK(to == 0);
        }
    }
    CHECK(bottoms == 1);
    CHECK(floors == 1);
}

TEST_CASE("a blank with a slot fewer keeps what is still the same",
          "[document][workholding][dovetail]") {
    using T = cad::SubShapeType;
    using Kind = cad::SubShapeGeometry::Kind;
    DovetailTenon t;
    t.width = 30.0;
    t.depth = 5.0;
    t.angleA = t.angleB = degToRad(60.0);
    t.slotWidth = 8.0;
    t.slotOffsets = {10.0, -20.0};
    t.slotAcross = {8.0, 8.0};
    const Vec3 size(60.0, 80.0, 25.0);
    const cad::Model before = dovetailBlank(t, size);
    t.slotOffsets = {10.0};
    t.slotAcross = {8.0};
    const cad::Model after = dovetailBlank(t, size);
    REQUIRE(cad::subShapeCount(before, T::Face) != cad::subShapeCount(after, T::Face));
    CHECK_FALSE(resizedSubShapes(before, after));
    const SubShapeMap map = sharedSubShapes(before, after);
    REQUIRE(static_cast<int>(map.faces.size()) == cad::subShapeCount(before, T::Face));
    REQUIRE(static_cast<int>(map.edges.size()) == cad::subShapeCount(before, T::Edge));
    REQUIRE(static_cast<int>(map.vertices.size()) == cad::subShapeCount(before, T::Vertex));

    // No two faces, edges or corners go to the same one.
    for (const std::vector<int>* to : {&map.faces, &map.edges, &map.vertices}) {
        std::set<int> seen;
        for (const int i : *to) {
            CHECK((i == 0 || seen.insert(i).second));
        }
    }
    // Each face found is the same kind and faces the same way. The top, the flank the slots do
    // not open through and the round end of the slot that stays are found; of the two round
    // ends only that one.
    int found = 0;
    int rounds = 0;
    bool top = false;
    bool flankA = false;
    for (int i = 1; i <= cad::subShapeCount(before, T::Face); ++i) {
        const cad::SubShapeGeometry from = cad::subShapeGeometry(before, T::Face, i);
        const int to = map.of(T::Face, i);
        if (to == 0) {
            continue;
        }
        ++found;
        const cad::SubShapeGeometry now = cad::subShapeGeometry(after, T::Face, to);
        CHECK(from.kind == now.kind);
        if (from.kind == Kind::Plane) {
            CHECK(near(from.direction, now.direction));
            // The same plane (the blank did not move), not another that faces the same way.
            CHECK(from.point.dot(from.direction) == Approx(now.point.dot(now.direction)));
            top = top || (near(from.direction, Vec3::UnitZ()) && now.point.z() == Approx(25.0));
            flankA = flankA || (from.direction.x() < -0.1 && std::abs(from.direction.z()) > 0.1);
        } else {
            ++rounds;
            CHECK(from.point.y() == Approx(10.0)); // the slot that stays
        }
    }
    CHECK(top);
    CHECK(flankA);
    CHECK(rounds == 1);
    CHECK(found >= 6);
    CHECK(std::count_if(map.edges.begin(), map.edges.end(), [](int i) { return i > 0; }) > 0);
    CHECK(std::count_if(map.vertices.begin(), map.vertices.end(), [](int i) { return i > 0; }) > 0);
    // The same solid: every face and corner is found where it is.
    const SubShapeMap self = sharedSubShapes(before, before);
    for (int i = 1; i <= cad::subShapeCount(before, T::Face); ++i) {
        CHECK(self.of(T::Face, i) == i);
    }
    for (int i = 1; i <= cad::subShapeCount(before, T::Edge); ++i) {
        // Two edges between the same two faces are not told apart.
        CHECK((self.of(T::Edge, i) == i || self.of(T::Edge, i) == 0));
    }
    for (int i = 1; i <= cad::subShapeCount(before, T::Vertex); ++i) {
        CHECK(self.of(T::Vertex, i) == i);
    }
}

TEST_CASE("a slot depth in a file from before slots were the tenon's depth is read past",
          "[document][workholding][dovetail][io]") {
    WorkholdingTemplate w = fixture("dovetail.ocamhold").workholding;
    w.holdings.front().slotWidth = 8.0;
    w.holdings.front().slotOffsets = {10.0};
    Json doc = toJson(w);
    CHECK_FALSE(doc.at("holdings").at(0).contains("slot_depth"));
    doc.at("holdings").at(0)["slot_depth"] = 3.0;
    CHECK(workholdingFromJson(doc, "test") == w);
}
