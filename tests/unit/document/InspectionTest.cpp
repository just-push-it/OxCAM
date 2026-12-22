// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Manual inspections (issue #307, DL-0124): tolerance limits and pass/fail, nominals from the
// model, the file form, the characteristic and inspected_part commands with undo, the property
// panel's changes run as commands, and the CSV export.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/GeometryIds.hpp>
#include <ocam/document/Inspection.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
namespace hp = ocam::fixtures::hole_plate;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

const std::filesystem::path kFixtures = OCAM_FIXTURE_DIR;

std::string utf8(const std::filesystem::path& p) {
    const std::u8string text = p.u8string();
    return {text.begin(), text.end()};
}

Document holePlate() {
    Document doc = cmd::newProject(Json{{"name", "Plate"}});
    (void)cmd::run(doc, "model.import", Json{{"path", utf8(kFixtures / "hole_plate.step")}});
    return doc;
}

/// The geometry id of the first face or edge of the hole plate `match` accepts.
std::string idOf(const Document& doc, cad::SubShapeType type,
                 const std::function<bool(const cad::SubShapeGeometry&)>& match) {
    const ModelEntry& entry = doc.project().models.front();
    const cad::Model& model = *doc.model(entry.id);
    for (int i = 1; i <= cad::subShapeCount(model, type); ++i) {
        if (match(cad::subShapeGeometry(model, type, i))) {
            return geometryId(
                doc.project(), entry,
                type == cad::SubShapeType::Face ? GeometryKind::Face : GeometryKind::Edge, i);
        }
    }
    FAIL("no such sub-shape on the hole plate");
    return {};
}

using K = cad::SubShapeGeometry::Kind;

/// The through hole's wall (Ø10 at 20, 20).
std::string throughWall(const Document& doc) {
    return idOf(doc, cad::SubShapeType::Face, [](const cad::SubShapeGeometry& g) {
        return g.kind == K::Cylinder && std::abs(g.radius - hp::kThroughDiameter / 2) < 1e-6;
    });
}
/// The flat-bottomed blind hole's wall (Ø8, 6 deep).
std::string flatWall(const Document& doc) {
    return idOf(doc, cad::SubShapeType::Face, [](const cad::SubShapeGeometry& g) {
        return g.kind == K::Cylinder && std::abs(g.radius - hp::kFlatDiameter / 2) < 1e-6;
    });
}
/// The outermost planar face whose outward normal is `normal` (the plate's top, bottom, sides).
std::string planeFacing(const Document& doc, const Vec3& normal) {
    const ModelEntry& entry = doc.project().models.front();
    const cad::Model& model = *doc.model(entry.id);
    int best = 0;
    double reach = -1e9;
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Face); ++i) {
        const cad::SubShapeGeometry g = cad::subShapeGeometry(model, cad::SubShapeType::Face, i);
        if (g.kind == K::Plane && (g.direction - normal).norm() < 1e-9 &&
            g.point.dot(normal) > reach) {
            reach = g.point.dot(normal);
            best = i;
        }
    }
    REQUIRE(best > 0);
    return geometryId(doc.project(), entry, GeometryKind::Face, best);
}

/// Runs an edit; undo puts the project back exactly, redo makes it again exactly.
Json exactly(Document& doc, std::string_view name, const Json& args) {
    const Project before = doc.project();
    const Json result = cmd::run(doc, name, args);
    const Project after = doc.project();
    INFO(name);
    CHECK_FALSE(after == before);
    doc.undo();
    CHECK(doc.project() == before);
    doc.redo();
    CHECK(doc.project() == after);
    return result;
}

cmd::CommandError refused(Document& doc, std::string_view name, const Json& args) {
    const Project before = doc.project();
    try {
        (void)cmd::run(doc, name, args);
    } catch (const cmd::CommandError& e) {
        CHECK(doc.project() == before);
        return e;
    }
    FAIL("expected " << name << " to be refused");
    return cmd::CommandError(ErrorCode::Internal, "", "", "");
}

Characteristic sized(double nominal, CharacteristicTolerance tolerance) {
    Characteristic c;
    c.nominal = nominal;
    c.tolerance = tolerance;
    return c;
}

MeasuredValue valueOf(const Characteristic& c, double v) {
    return MeasuredValue{c.id, v, std::nullopt};
}

} // namespace

TEST_CASE("tolerance forms give their limits, and a value passes inside them",
          "[document][inspection]") {
    const Characteristic symmetric = sized(10.0, {ToleranceForm::Symmetric, 0.02, 0.0, 0.0});
    CHECK(toleranceLimits(symmetric).lower == Approx(9.98));
    CHECK(toleranceLimits(symmetric).upper == Approx(10.02));
    const Characteristic deviations = sized(10.0, {ToleranceForm::Deviations, 0.0, 0.05, -0.02});
    CHECK(toleranceLimits(deviations).lower == Approx(9.98));
    CHECK(toleranceLimits(deviations).upper == Approx(10.05));
    const Characteristic fit = sized(10.0, {ToleranceForm::Deviations, 0.0, 0.05, 0.02});
    CHECK(toleranceLimits(fit).lower == Approx(10.02));
    const Characteristic limits = sized(10.0, {ToleranceForm::Limits, 0.0, 10.1, 9.9});
    CHECK(toleranceLimits(limits).lower == 9.9);
    CHECK(toleranceLimits(limits).upper == 10.1);

    // The limits themselves pass, a value past them fails, no value is no verdict.
    MeasuredValue at = valueOf(deviations, 10.05);
    CHECK(judge(deviations, &at) == Verdict::Pass);
    at.value = 9.98;
    CHECK(judge(deviations, &at) == Verdict::Pass);
    at.value = 10.0501;
    CHECK(judge(deviations, &at) == Verdict::Fail);
    at.value = 9.9799;
    CHECK(judge(deviations, &at) == Verdict::Fail);
    CHECK(judge(deviations, nullptr) == Verdict::None);
    // A value typed in inches at the limit still passes.
    MeasuredValue inch =
        valueOf(symmetric, toMm(toleranceLimits(symmetric).upper / 25.4, LengthUnit::Inch));
    CHECK(judge(symmetric, &inch) == Verdict::Pass);

    // A note is accepted or not.
    Characteristic note;
    note.type = MeasurementType::Note;
    MeasuredValue accepted{note.id, std::nullopt, true};
    CHECK(judge(note, &accepted) == Verdict::Pass);
    accepted.accepted = false;
    CHECK(judge(note, &accepted) == Verdict::Fail);

    // Another form, the same zone.
    for (ToleranceForm form : {ToleranceForm::Deviations, ToleranceForm::Limits}) {
        Characteristic c = deviations;
        c.tolerance = *toleranceInForm(deviations, ToleranceForm::Limits);
        c.tolerance = *toleranceInForm(c, form);
        CHECK(toleranceLimits(c).lower == Approx(9.98));
        CHECK(toleranceLimits(c).upper == Approx(10.05));
    }
    // A zone off the nominal is no ±: it would widen (a 9.96 failing would pass) or narrow.
    CHECK_FALSE(toleranceInForm(deviations, ToleranceForm::Symmetric));
    CHECK_FALSE(toleranceInForm(fit, ToleranceForm::Symmetric));
    // A centred one is, with the same limits, also from limits typed in inches.
    Characteristic centred = sized(10.0, {ToleranceForm::Limits, 0.0, 10.02, 9.98});
    const auto plus = toleranceInForm(centred, ToleranceForm::Symmetric);
    REQUIRE(plus);
    CHECK(plus->plus == Approx(0.02));
    centred.tolerance = {ToleranceForm::Limits, 0.0, toMm(0.3945, LengthUnit::Inch),
                         toMm(0.3935, LengthUnit::Inch)};
    centred.nominal = toMm(0.394, LengthUnit::Inch);
    CHECK(toleranceInForm(centred, ToleranceForm::Symmetric));
    // A limit moved however little is moved: no ± or deviations that round it.
    for (double lower : {9.9800000005, 9.9800000000005}) {
        const Characteristic nearly = sized(10.0, {ToleranceForm::Limits, 0.0, 10.02, lower});
        CHECK_FALSE(toleranceInForm(nearly, ToleranceForm::Symmetric));
    }
    const Characteristic wide = sized(10.0, {ToleranceForm::Limits, 0.0, 12.0, 0.1});
    CHECK_FALSE(toleranceInForm(wide, ToleranceForm::Deviations)); // 10 + (0.1 - 10) != 0.1
    // A deviation from a huge nominal loses the limit to rounding: no deviations of it.
    const Characteristic huge = sized(1e16, {ToleranceForm::Limits, 0.0, 2.0, 1.0});
    CHECK_FALSE(toleranceInForm(huge, ToleranceForm::Deviations));
    CHECK_FALSE(toleranceInForm(huge, ToleranceForm::Symmetric));
    const Characteristic ten = sized(10.0, {ToleranceForm::Limits, 0.0, 12.0, 1.0});
    REQUIRE(toleranceInForm(ten, ToleranceForm::Deviations));
    CHECK(toleranceInForm(ten, ToleranceForm::Deviations)->lower == Approx(-9.0));
}

TEST_CASE("a part passes when every characteristic passes", "[document][inspection]") {
    Inspection inspection;
    inspection.characteristics.push_back(sized(10.0, {ToleranceForm::Symmetric, 0.1, 0, 0}));
    inspection.characteristics.push_back(sized(20.0, {ToleranceForm::Symmetric, 0.1, 0, 0}));
    InspectedPart part;
    part.values.push_back(valueOf(inspection.characteristics[0], 10.05));
    CHECK(judgePart(inspection, part) == Verdict::None); // one is missing
    part.values.push_back(valueOf(inspection.characteristics[1], 19.95));
    CHECK(judgePart(inspection, part) == Verdict::Pass);
    part.values[1].value = 20.2;
    CHECK(judgePart(inspection, part) == Verdict::Fail);
    part.values.erase(part.values.begin());
    CHECK(judgePart(inspection, part) == Verdict::Fail); // a failure whatever is missing
}

TEST_CASE("nominals come from the model's features", "[document][inspection]") {
    Document doc = holePlate();
    const auto nominal = [&](MeasurementType type, const std::vector<std::string>& ids) {
        const Json added =
            cmd::run(doc, "characteristic.add",
                     Json{{"features", ids}, {"fields", {{"type", toString(type)}}}});
        const Characteristic& c = doc.project().inspection.characteristics.back();
        CHECK(c.id.toString() == added.at("id").get<std::string>());
        return modelNominal(doc, type, c.features);
    };
    const std::string through = throughWall(doc);
    const std::string top = planeFacing(doc, Vec3::UnitZ());
    const std::string bottom = planeFacing(doc, -Vec3::UnitZ());
    const std::string left = planeFacing(doc, -Vec3::UnitX());
    const std::string right = planeFacing(doc, Vec3::UnitX());

    CHECK(*nominal(MeasurementType::Diameter, {through}) == Approx(hp::kThroughDiameter));
    CHECK(*nominal(MeasurementType::Radius, {through}) == Approx(hp::kThroughDiameter / 2));
    CHECK(*nominal(MeasurementType::Distance, {top, bottom}) == Approx(hp::kThickness));
    CHECK(*nominal(MeasurementType::Distance, {left, right}) == Approx(hp::kSize));
    // From a side face to the hole's axis.
    CHECK(*nominal(MeasurementType::Distance, {left, through}) == Approx(hp::kThroughX));
    // A distance on one hole's wall is its depth; the flat-bottomed blind hole's.
    CHECK(*nominal(MeasurementType::Distance, {flatWall(doc)}) == Approx(hp::kFlatDepth));
    // Faces at right angles, and parallel ones: the angle between them on the part.
    CHECK(*nominal(MeasurementType::Angle, {top, right}) == Approx(90.0));
    CHECK(*nominal(MeasurementType::Angle, {through, top}) == Approx(90.0));
    // Nothing to read: a diameter of a plane, a distance between faces at an angle.
    CHECK_FALSE(nominal(MeasurementType::Diameter, {top}));
    CHECK_FALSE(nominal(MeasurementType::Distance, {top, right}));
    CHECK_FALSE(nominal(MeasurementType::Note, {}));

    // characteristic.add took the nominal from the model.
    (void)cmd::run(doc, "characteristic.add",
                   Json{{"features", {through}}, {"fields", {{"type", "diameter"}}}});
    CHECK(doc.project().inspection.characteristics.back().nominal == Approx(hp::kThroughDiameter));
}

TEST_CASE("a characteristic is drawn as a dimension that measures its nominal",
          "[document][inspection]") {
    Document doc = holePlate();
    using Dim = MeasurementDimension;
    const auto dimension = [&](MeasurementType type, const std::vector<std::string>& ids) {
        (void)cmd::run(doc, "characteristic.add",
                       Json{{"features", ids}, {"fields", {{"type", toString(type)}}}});
        const Characteristic& c = doc.project().inspection.characteristics.back();
        return std::pair(measurementDimension(doc, c), c.nominal);
    };
    const auto length = [](const Dim& d) {
        return (d.second - d.first).norm();
    };
    const auto angle = [](const Dim& d) {
        const Vec3 a = (d.first - d.centre).normalized();
        const Vec3 b = (d.second - d.centre).normalized();
        return std::acos(std::clamp(a.dot(b), -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
    };
    const std::string through = throughWall(doc);
    const std::string top = planeFacing(doc, Vec3::UnitZ());
    const std::string bottom = planeFacing(doc, -Vec3::UnitZ());
    const std::string left = planeFacing(doc, -Vec3::UnitX());
    const std::string right = planeFacing(doc, Vec3::UnitX());

    // A diameter and a radius: the hole's circle, on its axis.
    for (MeasurementType type : {MeasurementType::Diameter, MeasurementType::Radius}) {
        const auto [d, nominal] = dimension(type, {through});
        REQUIRE(d);
        CHECK(d->kind ==
              (type == MeasurementType::Diameter ? Dim::Kind::Diameter : Dim::Kind::Radius));
        CHECK(d->radius == Approx(hp::kThroughDiameter / 2));
        CHECK(std::abs(d->normal.z()) == Approx(1.0));
        CHECK((d->first - d->centre).norm() == Approx(hp::kThroughDiameter / 2));
    }
    // Distances: a line as long as the nominal, square to the faces, in a plane through it.
    for (const auto& [a, b] :
         {std::pair(top, bottom), std::pair(left, right), std::pair(left, through)}) {
        const auto [d, nominal] = dimension(MeasurementType::Distance, {a, b});
        REQUIRE(d);
        CHECK(d->kind == Dim::Kind::Length);
        CHECK(length(*d) == Approx(nominal));
        CHECK(std::abs(d->normal.dot(d->second - d->first)) < 1e-9);
    }
    // A plane and a circle: from the plane to the circle's centre (the through hole's top edge,
    // the plate's thickness above its bottom).
    {
        const std::string topEdge =
            idOf(doc, cad::SubShapeType::Edge, [](const cad::SubShapeGeometry& g) {
                return g.kind == K::Circle &&
                       std::abs(g.radius - hp::kThroughDiameter / 2) < 1e-6 &&
                       std::abs(g.point.z() - hp::kThickness) < 1e-6;
            });
        const auto [d, nominal] = dimension(MeasurementType::Distance, {bottom, topEdge});
        REQUIRE(d);
        CHECK(nominal == Approx(hp::kThickness));
        CHECK(length(*d) == Approx(nominal));
    }
    // A distance on one hole's wall, its depth: along the wall, as long as the hole is deep.
    {
        const auto [d, nominal] = dimension(MeasurementType::Distance, {flatWall(doc)});
        REQUIRE(d);
        CHECK(length(*d) == Approx(hp::kFlatDepth));
        CHECK(std::abs((d->second - d->first).normalized().z()) == Approx(1.0));
    }
    // A distance on a drill point, its depth: each end on the cone's wall (Ø6 at its top, nothing
    // at the tip), measured along its axis.
    {
        const std::string tip =
            idOf(doc, cad::SubShapeType::Face,
                 [](const cad::SubShapeGeometry& g) { return g.kind == K::Cone; });
        const auto [d, nominal] = dimension(MeasurementType::Distance, {tip});
        REQUIRE(d);
        CHECK(std::abs(d->along.z()) == Approx(1.0));
        CHECK(std::abs(d->along.dot(d->second - d->first)) == Approx(hp::drillTipLength()));
        const Vec3 axis(hp::kDrillX, hp::kDrillY, 0.0);
        const auto fromAxis = [&](const Vec3& p) {
            return Vec3(p.x() - axis.x(), p.y() - axis.y(), 0.0).norm();
        };
        const double wide = std::max(fromAxis(d->first), fromAxis(d->second));
        const double narrow = std::min(fromAxis(d->first), fromAxis(d->second));
        CHECK(wide == Approx(hp::kDrillDiameter / 2));
        CHECK(narrow == Approx(0.0).margin(1e-6));
    }
    // Angles: sides at the nominal, between faces, and between an axis and a face.
    for (const auto& [a, b] : {std::pair(top, right), std::pair(through, top)}) {
        const auto [d, nominal] = dimension(MeasurementType::Angle, {a, b});
        REQUIRE(d);
        CHECK(d->kind == Dim::Kind::Angle);
        CHECK(angle(*d) == Approx(nominal));
    }
    // Nothing to draw: parallel faces' angle, a plane's diameter, a distance on one face.
    CHECK_FALSE(dimension(MeasurementType::Angle, {top, bottom}).first);
    CHECK_FALSE(dimension(MeasurementType::Diameter, {top}).first);
    CHECK_FALSE(dimension(MeasurementType::Distance, {top}).first);
}

TEST_CASE("characteristics and parts by command, undone exactly", "[document][inspection]") {
    Document doc = holePlate();
    const std::string through = throughWall(doc);

    const Json added = exactly(doc, "characteristic.add",
                               Json{{"features", {through}},
                                    {"fields",
                                     {{"type", "diameter"},
                                      {"tolerance", {{"form", "symmetric"}, {"plus", 0.02}}},
                                      {"method", "pin gauge"}}}});
    const Inspection& inspection = doc.project().inspection;
    REQUIRE(inspection.characteristics.size() == 1);
    const Characteristic first = inspection.characteristics.front();
    CHECK(first.number == 1);
    CHECK(first.nominal == Approx(hp::kThroughDiameter));
    CHECK(first.method == "pin gauge");
    CHECK(first.features.size() == 1);

    // The next takes the next number; a number names one.
    (void)exactly(doc, "characteristic.add",
                  Json{{"fields", {{"type", "note"}, {"method", "no burrs"}}}});
    CHECK(inspection.characteristics.back().number == 2);
    (void)exactly(doc, "characteristic.set",
                  Json{{"characteristic", "1"}, {"fields", {{"nominal", 10.01}}}});
    CHECK(inspection.characteristics.front().nominal == 10.01);
    // A typed nominal stays until the features or the type change.
    (void)exactly(doc, "characteristic.set",
                  Json{{"characteristic", "1"}, {"fields", {{"type", "radius"}}}});
    CHECK(inspection.characteristics.front().nominal == Approx(hp::kThroughDiameter / 2));

    // Refusals.
    CHECK(refused(doc, "characteristic.set",
                  Json{{"characteristic", "1"}, {"fields", {{"type", "length"}}}})
              .path() == "/fields");
    CHECK(refused(doc, "characteristic.set",
                  Json{{"characteristic", "1"}, {"features", {through, through}}})
              .path() == "/fields");
    CHECK(refused(doc, "characteristic.set", Json{{"characteristic", "9"}}).path() ==
          "/characteristic");
    // Raw references are the panel's: an agent names features by id.
    Json raw = toJson(first).at("features");
    CHECK(refused(doc, "characteristic.add", Json{{"fields", {{"features", raw}}}}).path() ==
          "/fields/features");

    // A part.
    const std::string id = added.at("id").get<std::string>();
    const std::string note = inspection.characteristics.back().id.toString();
    (void)exactly(doc, "inspected_part.add",
                  Json{{"fields",
                        {{"serial", "SN-1"},
                         {"date", "2026-12-17"},
                         {"inspector", "AL"},
                         {"values",
                          {{{"characteristic", id}, {"value", 5.01}},
                           {{"characteristic", note}, {"accepted", true}}}}}}});
    REQUIRE(inspection.parts.size() == 1);
    CHECK(judgePart(inspection, inspection.parts.front()) == Verdict::Pass);
    CHECK_THAT(refused(doc, "inspected_part.add",
                       Json{{"fields", {{"values", {{{"characteristic", note}, {"value", 1.0}}}}}}})
                   .what(),
               ContainsSubstring("note"));
    CHECK_THAT(
        refused(doc, "inspected_part.add", Json{{"fields", {{"date", "17/12/2026"}}}}).what(),
        ContainsSubstring("yyyy-mm-dd"));
    // A date in the calendar: the days of its month, February in a leap year.
    for (const char* date :
         {"2026-02-29", "2026-02-31", "2026-04-31", "1900-02-29", "2026-13-01"}) {
        CAPTURE(date);
        CHECK_THAT(refused(doc, "inspected_part.add", Json{{"fields", {{"date", date}}}}).what(),
                   ContainsSubstring("yyyy-mm-dd"));
    }
    for (const char* date : {"2026-02-28", "2028-02-29", "2000-02-29", "2026-12-31"}) {
        CAPTURE(date);
        CHECK_NOTHROW(
            inspectedPartFromJson(Json{{"id", Uuid::generate().toString()}, {"date", date}}));
    }
    // A misspelt field is refused, naming it, not dropped.
    CHECK_THAT(refused(doc, "characteristic.add", Json{{"fields", {{"nomnial", 3.0}}}}).what(),
               ContainsSubstring("nomnial"));
    CHECK_THAT(refused(doc, "characteristic.set",
                       Json{{"characteristic", "1"},
                            {"fields", {{"tolerance", {{"form", "symmetric"}, {"plsu", 0.1}}}}}})
                   .what(),
               ContainsSubstring("plsu"));
    CHECK_THAT(refused(doc, "inspected_part.add", Json{{"fields", {{"inspecter", "AL"}}}}).what(),
               ContainsSubstring("inspecter"));
    CHECK_THAT(refused(doc, "inspected_part.add",
                       Json{{"fields", {{"values", {{{"characteristic", id}, {"valeu", 5.0}}}}}}})
                   .what(),
               ContainsSubstring("valeu"));
    // A tolerance changed to another form keeps the keys of both (a merge patch): they are its own.
    (void)exactly(
        doc, "characteristic.set",
        Json{{"characteristic", "1"},
             {"fields",
              {{"tolerance", {{"form", "deviations"}, {"upper", 0.02}, {"lower", -0.02}}}}}});
    (void)exactly(doc, "characteristic.set",
                  Json{{"characteristic", "1"},
                       {"fields", {{"tolerance", {{"form", "symmetric"}, {"plus", 0.02}}}}}});
    CHECK_THAT(
        refused(doc, "inspected_part.add",
                Json{{"fields",
                      {{"values",
                        {{{"characteristic", Uuid::generate().toString()}, {"value", 1.0}}}}}}})
            .what(),
        ContainsSubstring("does not have"));
    (void)exactly(doc, "inspected_part.set",
                  Json{{"inspected_part", "SN-1"}, {"fields", {{"inspector", "BK"}}}});
    CHECK(inspection.parts.front().inspector == "BK");

    // inspection.get gives the limits and the results.
    const Json got = cmd::query(doc, "inspection.get", Json::object());
    CHECK(got.at("characteristics").at(0).at("lower_limit").get<double>() ==
          Approx(hp::kThroughDiameter / 2 - 0.02));
    CHECK(got.at("parts").at(0).at("result") == "pass");

    // A characteristic removed takes its values with it.
    (void)exactly(doc, "characteristic.remove", Json{{"characteristic", "1"}});
    CHECK(inspection.characteristics.size() == 1);
    CHECK(inspection.parts.front().values.size() == 1);
    (void)exactly(doc, "inspected_part.remove", Json{{"inspected_part", "SN-1"}});
    CHECK(inspection.parts.empty());
}

TEST_CASE("the inspection is saved in the project file", "[document][inspection]") {
    Document doc = holePlate();
    (void)cmd::run(
        doc, "characteristic.add",
        Json{{"features", {throughWall(doc)}},
             {"fields",
              {{"type", "diameter"},
               {"tolerance", {{"form", "deviations"}, {"upper", 0.05}, {"lower", -0.02}}},
               {"method", "bore gauge"}}}});
    const std::string id = doc.project().inspection.characteristics.front().id.toString();
    (void)cmd::run(doc, "inspected_part.add",
                   Json{{"fields",
                         {{"serial", "A, \"7\""},
                          {"date", "2026-12-17"},
                          {"values", {{{"characteristic", id}, {"value", 10.06}}}}}}});
    // Ids are the project's, one of each (as the file loads them): a part may not take a
    // characteristic's id.
    const Json sameId{{"fields", {{"id", id}, {"serial", "B"}}}};
    CHECK_THAT(refused(doc, "inspected_part.add", sameId).what(),
               ContainsSubstring("duplicate id"));
    CHECK(doc.project().inspection.parts.size() == 1);
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "oxcam_inspection_test.ocam";
    doc.save(path);
    const Document reopened = Document::open(path);
    std::filesystem::remove(path);
    CHECK(reopened.project().inspection == doc.project().inspection);
    CHECK(projectFromJson(toJson(doc.project())).inspection == doc.project().inspection);
    CHECK(toJson(Project{}).contains("inspection") == false); // nothing written while empty

    // A file whose plan and parts disagree, or with an id twice, does not load.
    const Json good = toJson(doc.project().inspection);
    const auto refusedLoad = [](const Json& j) {
        try {
            (void)inspectionFromJson(j);
        } catch (const Error& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    CHECK(refusedLoad(good).empty());
    Json twice = good;
    twice["characteristics"].push_back(good["characteristics"][0]);
    CHECK_THAT(refusedLoad(twice), ContainsSubstring("two characteristics"));
    Json samePart = good;
    samePart["parts"].push_back(good["parts"][0]);
    CHECK_THAT(refusedLoad(samePart), ContainsSubstring("two items"));
    Json noteValue = good;
    noteValue["characteristics"][0]["type"] = "note";
    CHECK_THAT(refusedLoad(noteValue), ContainsSubstring("is a note"));
    Json stray = good;
    stray["parts"][0]["values"][0]["characteristic"] = Uuid::generate().toString();
    CHECK_THAT(refusedLoad(stray), ContainsSubstring("does not have"));
    Json unmeasured = good;
    unmeasured["parts"][0]["values"] = Json::array();
    CHECK(refusedLoad(unmeasured).empty()); // not measured yet is fine
    // A type or a form given empty is refused, not taken as the default.
    Json emptyType = good;
    emptyType["characteristics"][0]["type"] = "";
    CHECK_THAT(refusedLoad(emptyType), ContainsSubstring("unknown measurement type"));
    // No depth, position or flatness types (#452): a distance on one hole's wall is its depth.
    for (const char* gone : {"depth", "position", "flatness"}) {
        Json dropped = good;
        dropped["characteristics"][0]["type"] = gone;
        CHECK_THAT(refusedLoad(dropped),
                   ContainsSubstring(fmt::format("unknown measurement type '{}'", gone)));
    }
    Json emptyForm = good;
    emptyForm["characteristics"][0]["tolerance"]["form"] = "";
    CHECK_THAT(refusedLoad(emptyForm), ContainsSubstring("unknown tolerance form"));

    // The CSV: a header, a row per characteristic per part, quoted where it must be.
    CHECK(inspectionCsv(doc.project()) ==
          "part,date,inspector,number,type,method,nominal,lower,upper,unit,measured,result\r\n"
          "\"A, \"\"7\"\"\",2026-12-17,,1,diameter,bore gauge,10.000,9.980,10.050,mm,10.060,"
          "fail\r\n");
    Project inches = doc.project();
    inches.displayUnit = LengthUnit::Inch;
    CHECK_THAT(inspectionCsv(inches),
               ContainsSubstring(",0.3937007874015748,0.3929133858267717,0.39566929133858275,in,"
                                 "0.3960629921259843,fail"));
    // Every digit the value has: a value just past a limit reads past it.
    Project past = doc.project();
    for (const double value : {10.05004, 10.05000004}) {
        past.inspection.parts.front().values.front().value = value;
        CHECK_THAT(inspectionCsv(past),
                   ContainsSubstring(",10.050,mm," + fmt::format("{}", value) + ",fail"));
    }
    for (const double value : {1e-9, 1.000000001e-9}) {
        past.inspection.parts.front().values.front().value = value;
        CHECK_THAT(inspectionCsv(past),
                   ContainsSubstring(value == 1e-9 ? ",mm,0.000000001,fail"
                                                   : ",mm,0.000000001000000001,fail"));
    }
    // A text a spreadsheet would read as a formula is written as text.
    past.inspection.parts.front().serial = "=HYPERLINK(\"x\")";
    past.inspection.parts.front().inspector = "-AL";
    past.inspection.characteristics.front().method = "@gauge";
    const std::string formulas = inspectionCsv(past);
    CHECK_THAT(formulas, ContainsSubstring("\"'=HYPERLINK(\"\"x\"\")\",2026-12-17,'-AL,1,"
                                           "diameter,'@gauge,"));
}

TEST_CASE("the panel's inspection changes run as commands", "[document][inspection][edits]") {
    Document byCommands = holePlate();
    (void)cmd::run(
        byCommands, "characteristic.add",
        Json{{"features", {throughWall(byCommands)}}, {"fields", {{"type", "diameter"}}}});
    Document byModify = byCommands.snapshot();
    const auto both = [&](const std::string& label, const std::function<void(Project&)>& change) {
        CHECK_NOTHROW(cmd::applyChange(byCommands, label, change));
        ::ocam::test::edit(byModify).modify(label, change);
        CHECK(byCommands.project() == byModify.project());
    };
    const Uuid second = Uuid::generate();
    const Uuid part = Uuid::generate();
    both("Add characteristic", [&](Project& p) {
        Characteristic c;
        c.id = second;
        c.number = 2;
        c.type = MeasurementType::Note;
        p.inspection.characteristics.push_back(c);
    });
    both("Edit characteristic", [&](Project& p) {
        Characteristic& c = p.inspection.characteristics.front();
        c.number = 3;
        c.tolerance = *toleranceInForm(c, ToleranceForm::Limits);
        c.method = "pin gauge";
    });
    both("Record part", [&](Project& p) {
        InspectedPart rec;
        rec.id = part;
        rec.serial = "1";
        rec.date = "2026-12-17";
        rec.values.push_back({p.inspection.characteristics.front().id, 10.0, std::nullopt});
        rec.values.push_back({second, std::nullopt, false});
        p.inspection.parts.push_back(rec);
    });
    // A type that takes the other kind of value drops the parts' values it does not take, as
    // characteristic.set does.
    both("Edit characteristic", [&](Project& p) {
        for (Characteristic& c : p.inspection.characteristics) {
            if (c.id == second) {
                c.type = MeasurementType::Diameter;
            }
        }
        dropUnfitValues(p.inspection, second);
    });
    CHECK(findValue(byCommands.project().inspection.parts.front(), second) == nullptr);
    (void)cmd::run(
        byCommands, "inspected_part.set",
        Json{{"inspected_part", "1"},
             {"fields",
              {{"values",
                {{{"characteristic",
                   byCommands.project().inspection.characteristics.front().id.toString()},
                  {"value", 10.0}},
                 {{"characteristic", second.toString()}, {"value", 4.0}}}}}}});
    byModify = byCommands.snapshot();
    // And by command: characteristic.set takes them in the same undo step.
    const Project beforeNote = byCommands.project();
    (void)cmd::run(byCommands, "characteristic.set",
                   Json{{"characteristic", second.toString()}, {"fields", {{"type", "note"}}}});
    CHECK(findValue(byCommands.project().inspection.parts.front(), second) == nullptr);
    byCommands.undo();
    CHECK(byCommands.project() == beforeNote);
    byCommands.redo();
    byModify = byCommands.snapshot();
    // A type with its starting tolerance (#436): one step, form and values, undone together.
    const Project beforeType = byCommands.project();
    both("Edit characteristic", [&](Project& p) {
        for (Characteristic& c : p.inspection.characteristics) {
            if (c.id == second) {
                c.type = MeasurementType::Angle;
                c.tolerance = {.form = ToleranceForm::Deviations, .upper = 0.5, .lower = -0.25};
            }
        }
    });
    byCommands.undo();
    CHECK(byCommands.project() == beforeType);
    byCommands.redo();
    // A characteristic deleted with its values, as characteristic.remove does.
    both("Delete characteristic", [&](Project& p) {
        std::erase_if(p.inspection.characteristics,
                      [&](const Characteristic& c) { return c.id == second; });
        for (InspectedPart& rec : p.inspection.parts) {
            std::erase_if(rec.values,
                          [&](const MeasuredValue& v) { return v.characteristic == second; });
        }
    });
    CHECK(byCommands.project().inspection.parts.front().values.size() == 1);
}
