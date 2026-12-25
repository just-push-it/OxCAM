// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "DocumentProbe.hpp"
#include "InputKeys.hpp"

#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Workholding.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double kGap = 50.0;

/// A made-up vise: a fixed jaw 150 mm wide with its face at Y 0, a moving jaw 50 mm from it whose
/// middle is `offset` along the jaws from the fixed one's, and 40 mm high jaws.
struct Vise {
    WorkholdingPackage package;
    std::map<std::string, cad::Model> models;
    WorkholdingAnswers answers;

    explicit Vise(double offset, FixtureType type = FixtureType::Vise) {
        add("Fixed jaw", Vec3(-75, -20, 0), Vec3(150, 20, 40));
        add("Moving jaw", Vec3(offset - 75, kGap, 0), Vec3(150, 20, 40));
        answers.type = type;
        answers.name = "Made-up vise";
        answers.moving = {part(1).id};
        if (type == FixtureType::SelfCentringVise) {
            answers.opposite = {part(0).id};
        }
        answers.faceA = face(0, Vec3::UnitY());
        answers.faceB = face(1, -Vec3::UnitY());
        answers.top = face(0, Vec3::UnitZ());
        answers.minOpening = 10.0;
        answers.maxOpening = 120.0;
    }

    void add(const char* name, const Vec3& min, const Vec3& size) {
        const cad::Model box = cad::boxSolid(min, size);
        const WorkholdingPart p = addWorkholdingPart(package, name, box);
        models.emplace(p.sha256, box);
    }
    const WorkholdingPart& part(std::size_t i) const { return package.workholding.parts.at(i); }
    WorkholdingPick face(std::size_t i, const Vec3& normal) const {
        const cad::Model& m = models.at(part(i).sha256);
        for (int f = 1; f <= cad::subShapeCount(m, cad::SubShapeType::Face); ++f) {
            if (pickedDatum("", part(i), m, cad::SubShapeType::Face, f)
                    .direction.isApprox(normal, 1e-9)) {
                return {part(i).id, cad::SubShapeType::Face, f, std::nullopt};
            }
        }
        FAIL("no such face");
        return {};
    }
    WorkholdingTemplate built() const {
        return buildWorkholding(answers, package.workholding.parts,
                                [this](const WorkholdingPart& p) { return &models.at(p.sha256); });
    }
    /// The vise as earlier versions set it up: its jaws along the line between the middles, the
    /// openings measured along it.
    WorkholdingTemplate earlier(double offset) const {
        WorkholdingTemplate w = built();
        const Vec3 line(offset, kGap, 0);
        const double share = w.members.size() > 1 ? 0.5 : 1.0;
        for (std::size_t i = 0; i < w.members.size(); ++i) {
            w.members[i].direction = (i == 0 ? 1.0 : -1.0) * line.normalized();
            w.members[i].minTravel = share * (10.0 - line.norm());
            w.members[i].maxTravel = share * (120.0 - line.norm());
        }
        return w;
    }
    WorkholdingTemplate reopened(const WorkholdingTemplate& w) const {
        WorkholdingPackage saved = package;
        saved.workholding = w;
        return readWorkholdingArchive(writeWorkholdingArchive(saved), "vise").workholding;
    }
};

const geom3d::Aabb3 kStock{Vec3(0, 0, -20), Vec3(100, 62, 0)};

WorkholdingPose posed(const WorkholdingTemplate& w) {
    SetupWorkholding placement;
    placement.templateId = w.id;
    placement.rotation = 90; // the stock's Y across the jaws
    placement.gripDepth = 5.0;
    return poseWorkholding(w, placement, kStock);
}

void checkHeldSquare(const WorkholdingTemplate& w) {
    const WorkholdingPose pose = posed(w);
    const Transform3 toVise = pose.templateToWcs.inverse();
    CHECK((toVise.linear() * Vec3::UnitY()).isApprox(Vec3::UnitY(), 1e-9));
    CHECK((toVise.linear() * Vec3::UnitX()).isApprox(Vec3::UnitX(), 1e-9));
    // Both faces on the stock, which sits on the middle of the fixed jaw's face.
    const StockHolding& h = w.holdings.front();
    const Vec3 a = pose.templateToWcs * datumAt(w, h.faceA, pose.travel).point;
    const Vec3 b = pose.templateToWcs * datumAt(w, h.faceB, pose.travel).point;
    CHECK_THAT(a.y(), WithinAbs(0.0, 1e-9));
    CHECK_THAT(b.y(), WithinAbs(62.0, 1e-9));
    CHECK_THAT(a.x(), WithinAbs(50.0, 1e-9));
}

} // namespace

TEST_CASE("a moving jaw closes square to the fixed jaw's face (#569)",
          "[document][workholding][jawtravel]") {
    // Past 50 mm the faces are further apart along the jaws than across them.
    for (const double offset : {0.0, 0.5, 30.0, -80.0}) {
        CAPTURE(offset);
        const WorkholdingTemplate w = Vise(offset).built();
        REQUIRE(w.members.size() == 1);
        CHECK(w.members[0].direction.isApprox(Vec3::UnitY(), 1e-9));
        const StockHolding& h = w.holdings.front();
        CHECK_THAT(holdingOpening(w, h, {}), WithinAbs(kGap, 1e-9));
        const auto range = openingRange(w, h);
        REQUIRE(range);
        CHECK_THAT(range->first, WithinAbs(10.0, 1e-9));
        CHECK_THAT(range->second, WithinAbs(120.0, 1e-9));
        CHECK_THAT(travelsForOpening(w, h, 62.0).at("Moving jaw"), WithinAbs(12.0, 1e-9));
        checkHeldSquare(w);
        CHECK(jawsHeldOffSquare(w) == (offset != 0.0));
    }
}

TEST_CASE("a self-centring vise's jaws close square to their faces (#569)",
          "[document][workholding][jawtravel]") {
    const Vise vise(30.0, FixtureType::SelfCentringVise);
    for (const WorkholdingTemplate& w : {vise.built(), vise.reopened(vise.earlier(30.0))}) {
        REQUIRE(w.members.size() == 2);
        CHECK(w.members[0].direction.isApprox(Vec3::UnitY(), 1e-9));
        CHECK(w.members[1].direction.isApprox(-Vec3::UnitY(), 1e-9));
        const auto range = openingRange(w, w.holdings.front());
        REQUIRE(range);
        CHECK_THAT(range->first, WithinAbs(10.0, 1e-9));
        CHECK_THAT(range->second, WithinAbs(120.0, 1e-9));
        checkHeldSquare(w);
    }
}

TEST_CASE("a saved vise's own jaw travel comes out square, a typed one stays (#569)",
          "[document][workholding][jawtravel][legacy]") {
    const Vise vise(30.0);
    WorkholdingTemplate saved = vise.earlier(30.0);
    SECTION("the wizard's direction, with the openings it was set up with") {
        const WorkholdingTemplate w = vise.reopened(saved);
        CHECK(w.members[0].direction.isApprox(Vec3::UnitY(), 1e-9));
        const auto range = openingRange(w, w.holdings.front());
        REQUIRE(range);
        CHECK_THAT(range->first, WithinAbs(10.0, 1e-9));
        CHECK_THAT(range->second, WithinAbs(120.0, 1e-9));
        checkHeldSquare(w);
        CHECK(vise.reopened(w) == w);
    }
    SECTION("in a project") {
        Project p;
        p.workholdings = {saved};
        const Project opened = projectFromJson(toJson(p), "project");
        CHECK(opened.workholdings.front().members[0].direction.isApprox(Vec3::UnitY(), 1e-9));
        CHECK(keyText(opened) != keyText(p));
    }
    SECTION("a typed direction") {
        saved.members[0].direction = Vec3(0.5, 1, 0).normalized();
        CHECK(vise.reopened(saved).members == saved.members);
    }
    SECTION("a typed square direction is another input to the cache keys") {
        saved.members[0].direction = Vec3::UnitY();
        CHECK(vise.reopened(saved).members == saved.members);
        Project p;
        p.workholdings = {saved};
        CHECK(Json::parse(keyText(p)).at("workholdings").at(0).contains("square_to_jaws"));
        checkHeldSquare(saved);
    }
    SECTION("jaws opposite each other: nothing changes") {
        const Vise straight(0.0);
        const WorkholdingTemplate w = straight.earlier(0.0);
        const WorkholdingTemplate again = straight.reopened(w);
        CHECK(again.members == w.members);
        CHECK(toJson(again) == toJson(w));
        CHECK(straight.reopened(again) == again);
        Project p;
        p.workholdings = {w};
        CHECK_FALSE(Json::parse(keyText(p)).at("workholdings").at(0).contains("square_to_jaws"));
    }
}

TEST_CASE("a saved project's toolpaths are out of date only where its vise was straightened (#569)",
          "[document][workholding][keys][jawtravel][legacy]") {
    const double offset = GENERATE(0.0, 45.0);
    CAPTURE(offset);
    Document doc = Document::open(std::filesystem::path(OCAM_SOURCE_DIR) /
                                  "tests/fixtures/project-v9/vise.ocam");
    test::edit(doc).modify("The vise as the wizard set it up", [&](Project& p) {
        WorkholdingTemplate& w = p.workholdings.front();
        const StockHolding h = w.holdings.front();
        const Vec3 a = w.findDatum(h.faceA)->point;
        for (WorkholdingDatum& d : w.datums) {
            if (d.name == h.faceB) {
                d.point.x() += offset;
                w.members.front().direction = (d.point - a).normalized();
            }
        }
    });
    const auto keys = [](const Document& d) {
        std::vector<std::string> out;
        const Setup& s = d.project().setups.front();
        for (const Operation& o : s.operations) {
            out.push_back(toolpathInputKey(d, s, o));
        }
        return out;
    };
    const std::vector<std::string> saved = keys(doc);
    REQUIRE(saved.size() == 2);
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() / "oxcam_jaw_travel.ocam";
    doc.save(file);
    const Document opened = Document::open(file);
    std::filesystem::remove(file);
    const std::vector<std::string> now = keys(opened);
    REQUIRE(now.size() == 2);
    const WorkholdingTemplate& w = opened.project().workholdings.front();
    CHECK(w.members.front().direction.isApprox(Vec3::UnitY(), 1e-9));
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK((now[i] == saved[i]) == (offset == 0.0));
    }
    CHECK((w == doc.project().workholdings.front()) == (offset == 0.0));
}

namespace {

/// Another jaw pair on the vise's moving member, of typed datums on it and on the base.
void addPair(WorkholdingTemplate& w, const Vec3& a, const Vec3& normal, const Vec3& b) {
    WorkholdingDatum fixed;
    fixed.name = "Second fixed face";
    fixed.kind = DatumKind::Typed;
    fixed.shape = DatumShape::Plane;
    fixed.point = a;
    fixed.direction = normal;
    WorkholdingDatum moving = fixed;
    moving.name = "Second moving face";
    moving.member = w.members.front().name;
    moving.point = b;
    moving.direction = -normal;
    w.datums.push_back(fixed);
    w.datums.push_back(moving);
    StockHolding h = w.holdings.front();
    h.name = "Second jaws";
    h.faceA = fixed.name;
    h.faceB = moving.name;
    w.holdings.push_back(h);
}

} // namespace

TEST_CASE("jaw pairs on one member: reading a vise again changes nothing (#569)",
          "[document][workholding][jawtravel][legacy]") {
    const Vise vise(30.0);
    WorkholdingTemplate saved = vise.earlier(30.0);
    const Vec3 line = Vec3(30, kGap, 0).normalized();
    SECTION("each pair's straight way is the other's slant: as stored") {
        addPair(saved, Vec3(0, 0, 40), line, Vec3(0, kGap, 40));
        const WorkholdingTemplate once = vise.reopened(saved);
        CHECK(once.members == saved.members);
        CHECK(vise.reopened(once).members == once.members);
    }
    SECTION("pairs that agree: straight, once") {
        const bool alsoSlanted = GENERATE(false, true);
        CAPTURE(alsoSlanted);
        addPair(saved, Vec3(0, 0, 40), Vec3::UnitY(),
                alsoSlanted ? Vec3(60, 2.0 * kGap, 40) : Vec3(0, 2.0 * kGap, 40));
        const WorkholdingTemplate once = vise.reopened(saved);
        CHECK(once.members[0].direction.isApprox(Vec3::UnitY(), 1e-9));
        const auto range = openingRange(once, once.holdings.front());
        REQUIRE(range);
        CHECK_THAT(range->first, WithinAbs(10.0, 1e-9));
        CHECK_THAT(range->second, WithinAbs(120.0, 1e-9));
        const WorkholdingTemplate twice = vise.reopened(once);
        CHECK(twice.members == once.members);
        CHECK(vise.reopened(twice).members == once.members);
    }
}

TEST_CASE("a jaw face midway between two datums is marked by what moves either (#569)",
          "[document][workholding][keys][jawtravel]") {
    WorkholdingTemplate w = Vise(0.0).built();
    CHECK_FALSE(jawsHeldOffSquare(w));
    WorkholdingMember second = w.members.front();
    second.name = "Second member";
    second.direction = Vec3(0.6, 0.8, 0);
    w.members.push_back(second);
    const std::string face = w.holdings.front().faceB;
    WorkholdingDatum other = *w.findDatum(face);
    other.name = "Other end";
    other.kind = DatumKind::Typed;
    other.part.reset();
    other.member = second.name;
    WorkholdingDatum offset;
    offset.name = "Offset of it";
    offset.kind = DatumKind::Offset;
    offset.from = other.name;
    WorkholdingDatum middle;
    middle.name = "Middle";
    middle.kind = DatumKind::Midpoint;
    middle.from = face;
    middle.to = offset.name;
    w.datums.insert(w.datums.end(), {other, offset, middle});
    w.holdings.front().faceB = middle.name;
    CHECK(jawsHeldOffSquare(w));
    w.members.back().direction = Vec3::UnitY();
    CHECK_FALSE(jawsHeldOffSquare(w));
}
