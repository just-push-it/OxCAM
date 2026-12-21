// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Inspection.hpp"

#include "ocam/document/Document.hpp"
#include "ocam/document/ProjectIo.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace ocam::document {

namespace {

constexpr std::array<std::pair<MeasurementType, std::string_view>, 8> kTypes{{
    {MeasurementType::Diameter, "diameter"},
    {MeasurementType::Radius, "radius"},
    {MeasurementType::Distance, "distance"},
    {MeasurementType::Depth, "depth"},
    {MeasurementType::Angle, "angle"},
    {MeasurementType::Position, "position"},
    {MeasurementType::Flatness, "flatness"},
    {MeasurementType::Note, "note"},
}};

constexpr std::array<std::pair<ToleranceForm, std::string_view>, 3> kForms{{
    {ToleranceForm::Symmetric, "symmetric"},
    {ToleranceForm::Deviations, "deviations"},
    {ToleranceForm::Limits, "limits"},
}};

/// The margin a value may be past a limit and still pass: rounding of a value typed in inches.
constexpr double kJudgeMargin = 1e-9;
/// A characteristic's highest number, as the file form takes it.
constexpr int kMostNumber = 1000000;
/// Two directions closer than this (their cross product) are parallel.
constexpr double kParallel = 1e-6;

[[noreturn]] void invalid(const std::string& message) {
    throw Error(ErrorCode::InvalidArgument, message);
}

/// A feature reduced to what a nominal is measured from, in the project frame.
struct Datum {
    enum class Kind { None, Plane, Axis, Point };
    Kind kind = Kind::None;
    cad::SubShapeGeometry::Kind shape = cad::SubShapeGeometry::Kind::Point;
    Vec3 point = Vec3::Zero();
    Vec3 direction = Vec3::Zero(); ///< A plane's outward normal, an axis's direction (unit).
    double radius = 0.0;
    double length = 0.0;           ///< A cylinder or cone: along its axis.
    Vec3 axisStart = Vec3::Zero(); ///< A cylinder or cone: its axis level with its ends.
    Vec3 axisEnd = Vec3::Zero();
    double startRadius = 0.0; ///< A cylinder or cone: its radius at `axisStart`, `axisEnd`.
    double endRadius = 0.0;
};

std::optional<Datum> datumOf(const Document& doc, const ShapeRef& ref) {
    const ModelEntry* entry = doc.project().findModel(ref.modelId);
    const cad::Model* model = doc.model(ref.modelId);
    if (!entry || !model) {
        return std::nullopt;
    }
    const auto index = cad::matchSubShape(*model, ref.type, ref.signature, ref.index);
    if (!index) {
        return std::nullopt;
    }
    const cad::SubShapeGeometry g = cad::subShapeGeometry(*model, ref.type, *index);
    const Transform3 toProject = entry->placement.normalized().toParent();
    using K = cad::SubShapeGeometry::Kind;
    Datum d;
    d.shape = g.kind;
    d.point = toProject * g.point;
    if (g.direction.norm() > 0.0) {
        d.direction = (toProject.linear() * g.direction).normalized();
    }
    d.radius = g.radius;
    switch (g.kind) {
    case K::Plane:
        d.kind = Datum::Kind::Plane;
        break;
    case K::Cylinder:
    case K::Cone:
        d.kind = Datum::Kind::Axis;
        d.length = (g.axisEnd - g.axisStart).norm();
        d.axisStart = toProject * g.axisStart;
        d.axisEnd = toProject * g.axisEnd;
        d.startRadius = g.startRadius;
        d.endRadius = g.endRadius;
        break;
    case K::Circle:
    case K::Line:
        d.kind = Datum::Kind::Axis;
        break;
    case K::Sphere:
    case K::Point:
        d.kind = Datum::Kind::Point;
        break;
    case K::Surface:
    case K::Curve:
        d.kind = Datum::Kind::None;
        break;
    }
    if (d.kind == Datum::Kind::Plane || d.kind == Datum::Kind::Axis) {
        if (d.direction.norm() == 0.0) {
            d.kind = Datum::Kind::None;
        }
    }
    return d;
}

bool parallel(const Vec3& a, const Vec3& b) {
    return a.cross(b).norm() < kParallel;
}

/// The distance from point `p` to the line through `a` along the unit `d`.
double toLine(const Vec3& p, const Vec3& a, const Vec3& d) {
    return (p - a).cross(d).norm();
}

std::optional<double> distanceBetween(const Datum& a, const Datum& b) {
    using D = Datum::Kind;
    if (a.kind == D::None || b.kind == D::None) {
        return std::nullopt;
    }
    if (b.kind == D::Plane && a.kind != D::Plane) {
        return distanceBetween(b, a);
    }
    if (b.kind == D::Axis && a.kind == D::Point) {
        return distanceBetween(b, a);
    }
    if (a.kind == D::Plane) {
        const double along = std::abs(a.direction.dot(b.point - a.point));
        switch (b.kind) {
        case D::Plane:
            return parallel(a.direction, b.direction) ? std::optional(along) : std::nullopt;
        case D::Axis:
            // A circle is measured by its centre; a line or a cylinder's axis only along the plane.
            if (b.shape == cad::SubShapeGeometry::Kind::Circle ||
                std::abs(a.direction.dot(b.direction)) < kParallel) {
                return along;
            }
            return std::nullopt;
        case D::Point:
            return along;
        case D::None:
            break;
        }
        return std::nullopt;
    }
    if (a.kind == D::Axis) {
        if (b.kind == D::Axis) {
            return parallel(a.direction, b.direction)
                       ? std::optional(toLine(b.point, a.point, a.direction))
                       : std::nullopt;
        }
        return toLine(b.point, a.point, a.direction); // a point
    }
    return (b.point - a.point).norm(); // two points
}

std::optional<double> angleBetween(const Datum& a, const Datum& b) {
    using D = Datum::Kind;
    if (a.kind == D::None || b.kind == D::None || a.kind == D::Point || b.kind == D::Point) {
        return std::nullopt;
    }
    const double cosine = std::clamp(a.direction.dot(b.direction), -1.0, 1.0);
    const double between = radToDeg(std::acos(cosine));
    if (a.kind == D::Plane && b.kind == D::Plane) {
        return 180.0 - between; // between the faces, as on the part
    }
    const double acute = radToDeg(std::acos(std::min(1.0, std::abs(cosine))));
    if (a.kind == D::Plane || b.kind == D::Plane) {
        return 90.0 - acute; // between the axis and the plane
    }
    return acute;
}

/// A unit vector across the unit `d`.
Vec3 across(const Vec3& d) {
    const Vec3 other = std::abs(d.z()) < 0.9 ? Vec3::UnitZ() : Vec3::UnitX();
    return d.cross(other).normalized();
}

/// The foot of `p` on the line through `a` along the unit `d`.
Vec3 onLine(const Vec3& p, const Vec3& a, const Vec3& d) {
    return a + d * d.dot(p - a);
}

/// The foot of `p` on a plane datum.
Vec3 onPlane(const Vec3& p, const Datum& plane) {
    return p - plane.direction * plane.direction.dot(p - plane.point);
}

/// The ends of the line a distance between two datums is drawn as: the shortest line between
/// them, near where they are (as distanceBetween measures it).
std::optional<std::pair<Vec3, Vec3>> distancePoints(const Datum& a, const Datum& b) {
    using D = Datum::Kind;
    if (!distanceBetween(a, b)) {
        return std::nullopt;
    }
    if (b.kind == D::Plane && a.kind != D::Plane) {
        return distancePoints(b, a);
    }
    if (b.kind == D::Axis && a.kind == D::Point) {
        return distancePoints(b, a);
    }
    const Vec3 middle = 0.5 * (a.point + b.point);
    if (a.kind == D::Plane) {
        // A circle is measured from its centre (as distanceBetween does); a line or a cylinder's
        // axis along the plane, from anywhere on it.
        const bool circle = b.shape == cad::SubShapeGeometry::Kind::Circle;
        const Vec3 to = b.kind == D::Plane             ? onPlane(middle, b)
                        : b.kind == D::Axis && !circle ? onLine(middle, b.point, b.direction)
                                                       : b.point;
        return std::pair(onPlane(to, a), to);
    }
    if (a.kind == D::Axis) {
        const Vec3 to = b.kind == D::Axis ? onLine(middle, b.point, b.direction) : b.point;
        return std::pair(onLine(to, a.point, a.direction), to);
    }
    return std::pair(a.point, b.point);
}

/// The angle between two datums as a vertex and a point on each side (as angleBetween measures
/// it): where they meet, along each towards where it is.
std::optional<MeasurementDimension> angleDimension(const Datum& a, const Datum& b) {
    using D = Datum::Kind;
    if (!angleBetween(a, b)) {
        return std::nullopt;
    }
    if (b.kind == D::Plane && a.kind == D::Axis) {
        return angleDimension(b, a);
    }
    // Two planes or two axes that are parallel, or an axis along a plane: no angle to draw.
    if (a.kind == b.kind ? parallel(a.direction, b.direction)
                         : std::abs(a.direction.dot(b.direction)) < kParallel) {
        return std::nullopt;
    }
    MeasurementDimension dim;
    dim.kind = MeasurementDimension::Kind::Angle;
    Vec3 first = Vec3::Zero();
    Vec3 second = Vec3::Zero();
    if (a.kind == D::Plane && b.kind == D::Plane) {
        // The faces meet along a line: the vertex on it nearest the faces, each side across it
        // away from its face (the same angle, drawn past the edge, off the part).
        const Vec3 line = a.direction.cross(b.direction).normalized();
        Mat3 rows;
        rows.row(0) = a.direction;
        rows.row(1) = b.direction;
        rows.row(2) = line;
        const Vec3 middle = 0.5 * (a.point + b.point);
        dim.centre = rows.inverse() *
                     Vec3(a.direction.dot(a.point), b.direction.dot(b.point), line.dot(middle));
        first = a.point - dim.centre;
        second = b.point - dim.centre;
        first = line * line.dot(first) - first;
        second = line * line.dot(second) - second;
    } else if (a.kind == D::Plane) {
        // An axis through a plane: where it crosses it; one side along the axis, the other its
        // shadow on the plane.
        const double t = a.direction.dot(a.point - b.point) / a.direction.dot(b.direction);
        dim.centre = b.point + b.direction * t;
        first = b.point - dim.centre;
        if (first.norm() < 1e-9) {
            first = b.direction * (b.direction.dot(a.direction) < 0 ? -1.0 : 1.0);
        }
        second = first - a.direction * a.direction.dot(first);
        if (second.norm() < 1e-9 * first.norm()) {
            second = onPlane(a.point, a) - dim.centre; // straight across it
            if (second.norm() < 1e-9) {
                second = across(a.direction);
            }
        }
        std::swap(first, second); // the plane's side first, as the features were given
    } else {
        // Two axes: from the point of the first nearest the second, along each towards where
        // it is, the acute angle between them.
        const Vec3 w = a.point - b.point;
        const double ab = a.direction.dot(b.direction);
        const double t = (ab * b.direction.dot(w) - a.direction.dot(w)) / (1.0 - ab * ab);
        dim.centre = a.point + a.direction * t;
        first = a.direction * (a.point - dim.centre).dot(a.direction);
        if (first.norm() < 1e-9) {
            first = a.direction;
        }
        second = b.direction * (b.point - dim.centre).dot(b.direction);
        if (second.norm() < 1e-9) {
            second = b.direction;
        }
        if (first.dot(second) < 0) {
            second = -second;
        }
    }
    if (first.norm() < 1e-9 || second.norm() < 1e-9) {
        return std::nullopt;
    }
    // Sides of one length, the mean of the two, so the arc between them is round.
    const double side = 0.5 * (first.norm() + second.norm());
    dim.first = dim.centre + first.normalized() * side;
    dim.second = dim.centre + second.normalized() * side;
    dim.normal = first.cross(second).normalized();
    return dim;
}

std::string trimmed(double value, int decimals, int atLeast) {
    std::string text = fmt::format("{:.{}f}", value, decimals);
    const std::size_t point = text.find('.');
    std::size_t keep = point + 1 + static_cast<std::size_t>(atLeast);
    while (text.size() > keep && text.back() == '0') {
        text.pop_back();
    }
    if (text.find_first_not_of("-0.") == std::string::npos) {
        // No "-0.000".
        text.erase(0, text.front() == '-' ? 1 : 0);
    }
    return text;
}

/// A date of the form yyyy-mm-dd that is in the calendar.
bool isDate(const std::string& text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
        return false;
    }
    for (std::size_t i : {0, 1, 2, 3, 5, 6, 8, 9}) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
    }
    const int year = std::stoi(text.substr(0, 4));
    const int month = std::stoi(text.substr(5, 2));
    const int day = std::stoi(text.substr(8, 2));
    if (month < 1 || month > 12) {
        return false;
    }
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    constexpr std::array<int, 12> kDays{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int days = month == 2 && leap ? 29 : kDays[static_cast<std::size_t>(month - 1)];
    return day >= 1 && day <= days;
}

/// Refuses a key of object `j` that is not one of `keys`: a misspelt field is not dropped.
void onlyKeys(const Json& j, std::initializer_list<std::string_view> keys, std::string_view what) {
    for (const auto& [key, value] : j.items()) {
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
            std::string known;
            for (std::string_view k : keys) {
                known += known.empty() ? "" : ", ";
                known += k;
            }
            invalid(fmt::format("{} has no '{}' ({})", what, key, known));
        }
    }
}

double number(const Json& j, const char* key, double fallback = 0.0) {
    if (!j.contains(key)) {
        return fallback;
    }
    if (!j.at(key).is_number()) {
        invalid(fmt::format("'{}' must be a number", key));
    }
    const double v = j.at(key).get<double>();
    if (!std::isfinite(v)) {
        invalid(fmt::format("'{}' must be a finite number", key));
    }
    return v;
}

std::string text(const Json& j, const char* key) {
    if (!j.contains(key)) {
        return {};
    }
    if (!j.at(key).is_string()) {
        invalid(fmt::format("'{}' must be a text", key));
    }
    return j.at(key).get<std::string>();
}

Uuid uuid(const Json& j, const char* key) {
    if (!j.contains(key) || !j.at(key).is_string()) {
        invalid(fmt::format("'{}' must be an id", key));
    }
    const auto id = Uuid::parse(j.at(key).get<std::string>());
    if (!id) {
        invalid(fmt::format("'{}' is not an id: {}", key, j.at(key).get<std::string>()));
    }
    return *id;
}

/// A CSV field (RFC 4180): quoted when it holds a comma, a quote or a line break.
/// A text a spreadsheet would read as a formula (=, +, -, @, a tab or a return first) with a
/// ' before it, which spreadsheets take as "text" (DL-0124).
std::string csvText(const std::string& text) {
    if (!text.empty() &&
        std::string_view("=+-@\t\r").find(text.front()) != std::string_view::npos) {
        return "'" + text;
    }
    return text;
}

/// A value in the CSV: the shortest decimal that reads back as the same number (so two values
/// that differ read differently, a value just past a limit reads past it), with at least
/// `atLeast` decimals.
std::string shortestText(double value, int atLeast) {
    std::string text = fmt::format("{}", value);
    // Scientific notation: the same digits, the point moved (no digit lost or added).
    if (const std::size_t e = text.find_first_of("eE"); e != std::string::npos) {
        const int exponent = std::stoi(text.substr(e + 1));
        std::string digits = text.substr(0, e);
        const bool negative = digits.front() == '-';
        if (negative) {
            digits.erase(0, 1);
        }
        int intDigits = static_cast<int>(digits.size());
        if (const std::size_t dot = digits.find('.'); dot != std::string::npos) {
            digits.erase(dot, 1);
            intDigits = static_cast<int>(dot);
        }
        const int point = intDigits + exponent;
        const int count = static_cast<int>(digits.size());
        if (point <= 0) {
            text = "0." + std::string(static_cast<std::size_t>(-point), '0') + digits;
        } else if (point >= count) {
            text = digits + std::string(static_cast<std::size_t>(point - count), '0');
        } else {
            text = digits.substr(0, static_cast<std::size_t>(point)) + "." +
                   digits.substr(static_cast<std::size_t>(point));
        }
        if (negative) {
            text.insert(0, "-");
        }
    }
    std::size_t point = text.find('.');
    if (point == std::string::npos) {
        point = text.size();
        text += '.';
    }
    while (text.size() - point - 1 < static_cast<std::size_t>(atLeast)) {
        text += '0';
    }
    if (text.back() == '.') {
        text.pop_back();
    }
    if (text.find_first_not_of("-0.") == std::string::npos) {
        text.erase(0, text.front() == '-' ? 1 : 0); // no "-0.000"
    }
    return text;
}

std::string csvNumber(MeasurementType type, double value, LengthUnit unit) {
    if (isAngle(type)) {
        return shortestText(value, 2);
    }
    return unit == LengthUnit::Inch ? shortestText(fromMm(value, unit), 4) : shortestText(value, 3);
}

std::string csvField(const std::string& field) {
    if (field.find_first_of(",\"\r\n") == std::string::npos) {
        return field;
    }
    std::string out = "\"";
    for (char c : field) {
        if (c == '"') {
            out += '"';
        }
        out += c;
    }
    return out + '"';
}

} // namespace

const Characteristic* Inspection::findCharacteristic(const Uuid& id) const {
    const auto it = std::find_if(characteristics.begin(), characteristics.end(),
                                 [&](const Characteristic& c) { return c.id == id; });
    return it == characteristics.end() ? nullptr : &*it;
}

std::string_view toString(MeasurementType type) noexcept {
    for (const auto& [t, name] : kTypes) {
        if (t == type) {
            return name;
        }
    }
    return "note";
}

std::optional<MeasurementType> parseMeasurementType(std::string_view text) noexcept {
    for (const auto& [t, name] : kTypes) {
        if (name == text) {
            return t;
        }
    }
    return std::nullopt;
}

const std::vector<MeasurementType>& measurementTypes() {
    static const std::vector<MeasurementType> types = [] {
        std::vector<MeasurementType> all;
        for (const auto& [t, name] : kTypes) {
            all.push_back(t);
        }
        return all;
    }();
    return types;
}

std::string_view toString(ToleranceForm form) noexcept {
    for (const auto& [f, name] : kForms) {
        if (f == form) {
            return name;
        }
    }
    return "symmetric";
}

std::optional<ToleranceForm> parseToleranceForm(std::string_view text) noexcept {
    for (const auto& [f, name] : kForms) {
        if (name == text) {
            return f;
        }
    }
    return std::nullopt;
}

int maxFeatures(MeasurementType type) noexcept {
    switch (type) {
    case MeasurementType::Distance:
    case MeasurementType::Depth:
    case MeasurementType::Angle:
        return 2;
    default:
        return 1;
    }
}

ToleranceLimits toleranceLimits(const Characteristic& c) noexcept {
    const CharacteristicTolerance& t = c.tolerance;
    switch (t.form) {
    case ToleranceForm::Symmetric:
        return {c.nominal - std::abs(t.plus), c.nominal + std::abs(t.plus)};
    case ToleranceForm::Deviations:
        return {c.nominal + std::min(t.lower, t.upper), c.nominal + std::max(t.lower, t.upper)};
    case ToleranceForm::Limits:
        return {std::min(t.lower, t.upper), std::max(t.lower, t.upper)};
    }
    return {c.nominal, c.nominal};
}

std::optional<CharacteristicTolerance> toleranceInForm(const Characteristic& c,
                                                       ToleranceForm form) noexcept {
    const ToleranceLimits limits = toleranceLimits(c);
    CharacteristicTolerance t;
    t.form = form;
    switch (form) {
    case ToleranceForm::Symmetric:
        // A zone centred on the nominal; another is caught below, as a ± would widen or narrow it.
        t.plus = std::max(0.0, limits.upper - c.nominal);
        break;
    case ToleranceForm::Deviations:
        t.upper = limits.upper - c.nominal;
        t.lower = limits.lower - c.nominal;
        break;
    case ToleranceForm::Limits:
        t.upper = limits.upper;
        t.lower = limits.lower;
        break;
    }
    // The same limits, to the last bit, or none: a limit moved however little (a zone off the
    // nominal as a ±, a deviation rounded) would change which values pass. A deviation near its
    // nominal is computed exactly (Sterbenz), so it gives its limit back exactly.
    Characteristic converted = c;
    converted.tolerance = t;
    const ToleranceLimits now = toleranceLimits(converted);
    if (now.lower != limits.lower || now.upper != limits.upper) {
        return std::nullopt;
    }
    return t;
}

Verdict judge(const Characteristic& c, const MeasuredValue* value) noexcept {
    if (!value) {
        return Verdict::None;
    }
    if (isNote(c.type)) {
        return value->accepted ? (*value->accepted ? Verdict::Pass : Verdict::Fail) : Verdict::None;
    }
    if (!value->value) {
        return Verdict::None;
    }
    const ToleranceLimits limits = toleranceLimits(c);
    const double v = *value->value;
    return v >= limits.lower - kJudgeMargin && v <= limits.upper + kJudgeMargin ? Verdict::Pass
                                                                                : Verdict::Fail;
}

Verdict judgePart(const Inspection& inspection, const InspectedPart& part) noexcept {
    bool all = !inspection.characteristics.empty();
    for (const Characteristic& c : inspection.characteristics) {
        const Verdict v = judge(c, findValue(part, c.id));
        if (v == Verdict::Fail) {
            return Verdict::Fail;
        }
        all = all && v == Verdict::Pass;
    }
    return all ? Verdict::Pass : Verdict::None;
}

const MeasuredValue* findValue(const InspectedPart& part, const Uuid& characteristic) noexcept {
    const auto it = std::find_if(part.values.begin(), part.values.end(),
                                 [&](const auto& v) { return v.characteristic == characteristic; });
    return it == part.values.end() ? nullptr : &*it;
}

void dropUnfitValues(Inspection& inspection, const Uuid& characteristic) {
    const Characteristic* c = inspection.findCharacteristic(characteristic);
    if (!c) {
        return;
    }
    const bool note = isNote(c->type);
    for (InspectedPart& part : inspection.parts) {
        std::erase_if(part.values, [&](const MeasuredValue& v) {
            return v.characteristic == characteristic &&
                   (note ? v.value.has_value() : v.accepted.has_value());
        });
    }
}

int mostCharacteristicNumber() noexcept {
    return kMostNumber;
}

int nextCharacteristicNumber(const Inspection& inspection) noexcept {
    int highest = 0;
    for (const Characteristic& c : inspection.characteristics) {
        highest = std::max(highest, c.number);
    }
    return highest + 1;
}

std::vector<const Characteristic*> characteristicsByNumber(const Inspection& inspection) {
    std::vector<const Characteristic*> out;
    for (const Characteristic& c : inspection.characteristics) {
        out.push_back(&c);
    }
    std::stable_sort(out.begin(), out.end(), [](const Characteristic* a, const Characteristic* b) {
        return a->number < b->number;
    });
    return out;
}

std::optional<double> modelNominal(const Document& doc, MeasurementType type,
                                   const std::vector<ShapeRef>& features) {
    switch (type) {
    case MeasurementType::Position:
    case MeasurementType::Flatness:
        return 0.0;
    case MeasurementType::Note:
        return std::nullopt;
    default:
        break;
    }
    std::vector<Datum> datums;
    for (const ShapeRef& ref : features) {
        const auto d = datumOf(doc, ref);
        if (!d) {
            return std::nullopt; // a feature not found: nothing to measure
        }
        datums.push_back(*d);
    }
    using K = cad::SubShapeGeometry::Kind;
    const auto round = [](const Datum& d) {
        return d.shape == K::Cylinder || d.shape == K::Circle || d.shape == K::Sphere;
    };
    switch (type) {
    case MeasurementType::Diameter:
    case MeasurementType::Radius:
        if (datums.size() == 1 && round(datums[0])) {
            return type == MeasurementType::Diameter ? 2.0 * datums[0].radius : datums[0].radius;
        }
        return std::nullopt;
    case MeasurementType::Depth:
        if (datums.size() == 1) {
            if (datums[0].shape == K::Cylinder || datums[0].shape == K::Cone) {
                return datums[0].length;
            }
            return std::nullopt;
        }
        [[fallthrough]];
    case MeasurementType::Distance:
        if (datums.size() == 2) {
            return distanceBetween(datums[0], datums[1]);
        }
        return std::nullopt;
    case MeasurementType::Angle:
        if (datums.size() == 2) {
            return angleBetween(datums[0], datums[1]);
        }
        return std::nullopt;
    default:
        return std::nullopt;
    }
}

std::optional<MeasurementDimension> measurementDimension(const Document& doc,
                                                         const Characteristic& c) {
    using K = cad::SubShapeGeometry::Kind;
    using Dim = MeasurementDimension;
    if (c.features.empty() || c.features.size() > static_cast<std::size_t>(maxFeatures(c.type))) {
        return std::nullopt;
    }
    std::vector<Datum> datums;
    for (const ShapeRef& ref : c.features) {
        const auto d = datumOf(doc, ref);
        if (!d) {
            return std::nullopt;
        }
        datums.push_back(*d);
    }
    const Datum& a = datums.front();
    Dim dim;
    switch (c.type) {
    case MeasurementType::Diameter:
    case MeasurementType::Radius: {
        if (a.shape != K::Cylinder && a.shape != K::Circle && a.shape != K::Sphere) {
            return std::nullopt;
        }
        dim.kind = c.type == MeasurementType::Diameter ? Dim::Kind::Diameter : Dim::Kind::Radius;
        dim.centre = a.point;
        dim.normal = a.shape == K::Sphere ? Vec3::UnitZ() : a.direction;
        dim.radius = a.radius;
        dim.first = dim.centre + across(dim.normal) * a.radius;
        return dim.radius > 0.0 ? std::optional(dim) : std::nullopt;
    }
    case MeasurementType::Depth:
        if (datums.size() == 1) {
            // A hole's depth: along its wall, from end to end.
            if (a.shape != K::Cylinder && a.shape != K::Cone) {
                return std::nullopt;
            }
            const Vec3 side = across(a.direction);
            // Each end on the wall: a cone's radius differs from end to end.
            dim.first = a.axisStart + side * a.startRadius;
            dim.second = a.axisEnd + side * a.endRadius;
            dim.normal = a.direction.cross(side).normalized();
            dim.along = a.direction;
            return (dim.second - dim.first).norm() > 1e-9 ? std::optional(dim) : std::nullopt;
        }
        [[fallthrough]];
    case MeasurementType::Distance: {
        if (datums.size() != 2) {
            return std::nullopt;
        }
        const auto ends = distancePoints(datums[0], datums[1]);
        if (!ends || (ends->second - ends->first).norm() < 1e-9) {
            return std::nullopt; // the same place: no line to draw
        }
        dim.first = ends->first;
        dim.second = ends->second;
        dim.normal = across((dim.second - dim.first).normalized());
        return dim;
    }
    case MeasurementType::Angle:
        if (datums.size() != 2) {
            return std::nullopt;
        }
        return angleDimension(datums[0], datums[1]);
    default:
        return std::nullopt;
    }
}

std::string_view unitName(MeasurementType type, LengthUnit unit) noexcept {
    if (isAngle(type)) {
        return "deg";
    }
    return toString(unit);
}

std::string valueText(MeasurementType type, double value, LengthUnit unit) {
    if (isAngle(type)) {
        return trimmed(value, 4, 2);
    }
    return unit == LengthUnit::Inch ? trimmed(fromMm(value, unit), 5, 4) : trimmed(value, 4, 3);
}

std::string toleranceText(const Characteristic& c, LengthUnit unit) {
    const CharacteristicTolerance& t = c.tolerance;
    const auto v = [&](double x) {
        return valueText(c.type, x, unit);
    };
    const auto signedText = [&](double x) {
        const std::string s = v(x);
        return s.front() == '-' ? s : "+" + s;
    };
    switch (t.form) {
    case ToleranceForm::Symmetric:
        return "±" + v(std::abs(t.plus));
    case ToleranceForm::Deviations:
        return signedText(t.upper) + "/" + signedText(t.lower);
    case ToleranceForm::Limits: {
        const ToleranceLimits limits = toleranceLimits(c);
        return v(limits.lower) + "/" + v(limits.upper);
    }
    }
    return {};
}

Json toJson(const Characteristic& c) {
    Json features = Json::array();
    for (const ShapeRef& ref : c.features) {
        features.push_back(shapeRefToJson(ref));
    }
    Json tolerance{{"form", std::string(toString(c.tolerance.form))}};
    if (c.tolerance.form == ToleranceForm::Symmetric) {
        tolerance["plus"] = c.tolerance.plus;
    } else {
        tolerance["upper"] = c.tolerance.upper;
        tolerance["lower"] = c.tolerance.lower;
    }
    return Json{{"id", c.id.toString()},
                {"number", c.number},
                {"type", std::string(toString(c.type))},
                {"features", std::move(features)},
                {"nominal", c.nominal},
                {"tolerance", std::move(tolerance)},
                {"method", c.method}};
}

Characteristic characteristicFromJson(const Json& j) {
    if (!j.is_object()) {
        invalid("a characteristic is an object");
    }
    onlyKeys(j, {"id", "number", "type", "features", "nominal", "tolerance", "method"},
             "a characteristic");
    Characteristic c;
    c.id = uuid(j, "id");
    if (j.contains("number")) {
        if (!j.at("number").is_number_integer() || j.at("number").get<long long>() < 1 ||
            j.at("number").get<long long>() > kMostNumber) {
            invalid("a characteristic's number is a whole number from 1");
        }
        c.number = j.at("number").get<int>();
    }
    // Diameter when it is not given; an empty or unknown name is refused.
    const std::string type = j.contains("type") ? text(j, "type") : std::string("diameter");
    const auto parsed = parseMeasurementType(type);
    if (!parsed) {
        invalid(fmt::format("unknown measurement type '{}' (diameter, radius, distance, depth, "
                            "angle, position, flatness or note)",
                            type));
    }
    c.type = *parsed;
    if (j.contains("features")) {
        if (!j.at("features").is_array()) {
            invalid("'features' is a list");
        }
        for (const Json& f : j.at("features")) {
            try {
                c.features.push_back(shapeRefFromJson(f));
            } catch (const std::exception&) {
                invalid("a feature is a face, edge or vertex reference");
            }
        }
    }
    if (static_cast<int>(c.features.size()) > maxFeatures(c.type)) {
        invalid(fmt::format("a {} has at most {} feature{}", toString(c.type), maxFeatures(c.type),
                            maxFeatures(c.type) == 1 ? "" : "s"));
    }
    c.nominal = number(j, "nominal");
    if (j.contains("tolerance")) {
        const Json& t = j.at("tolerance");
        if (!t.is_object()) {
            invalid("'tolerance' is an object");
        }
        onlyKeys(t, {"form", "plus", "upper", "lower"}, "a tolerance");
        const std::string form = t.contains("form") ? text(t, "form") : std::string("symmetric");
        const auto f = parseToleranceForm(form);
        if (!f) {
            invalid(
                fmt::format("unknown tolerance form '{}' (symmetric, deviations or limits)", form));
        }
        c.tolerance.form = *f;
        if (*f == ToleranceForm::Symmetric) {
            c.tolerance.plus = number(t, "plus");
            if (c.tolerance.plus < 0.0) {
                invalid("a symmetric tolerance is not negative");
            }
        } else {
            c.tolerance.upper = number(t, "upper");
            c.tolerance.lower = number(t, "lower");
            if (c.tolerance.lower > c.tolerance.upper) {
                invalid("a tolerance's lower value is above its upper one");
            }
        }
    }
    c.method = text(j, "method");
    return c;
}

Json toJson(const InspectedPart& part) {
    Json values = Json::array();
    for (const MeasuredValue& v : part.values) {
        Json value{{"characteristic", v.characteristic.toString()}};
        if (v.value) {
            value["value"] = *v.value;
        }
        if (v.accepted) {
            value["accepted"] = *v.accepted;
        }
        values.push_back(std::move(value));
    }
    return Json{{"id", part.id.toString()},
                {"serial", part.serial},
                {"date", part.date},
                {"inspector", part.inspector},
                {"values", std::move(values)}};
}

InspectedPart inspectedPartFromJson(const Json& j) {
    if (!j.is_object()) {
        invalid("a part is an object");
    }
    onlyKeys(j, {"id", "serial", "date", "inspector", "values"}, "a part");
    InspectedPart part;
    part.id = uuid(j, "id");
    part.serial = text(j, "serial");
    part.date = text(j, "date");
    if (!part.date.empty() && !isDate(part.date)) {
        invalid(fmt::format("a part's date is written yyyy-mm-dd, not '{}'", part.date));
    }
    part.inspector = text(j, "inspector");
    if (j.contains("values")) {
        if (!j.at("values").is_array()) {
            invalid("'values' is a list");
        }
        for (const Json& v : j.at("values")) {
            if (!v.is_object()) {
                invalid("a value is an object");
            }
            onlyKeys(v, {"characteristic", "value", "accepted"}, "a value");
            MeasuredValue m;
            m.characteristic = uuid(v, "characteristic");
            if (v.contains("value") && !v.at("value").is_null()) {
                m.value = number(v, "value");
            }
            if (v.contains("accepted") && !v.at("accepted").is_null()) {
                if (!v.at("accepted").is_boolean()) {
                    invalid("'accepted' is true or false");
                }
                m.accepted = v.at("accepted").get<bool>();
            }
            if (m.value && m.accepted) {
                invalid("a value has a number or is accepted or not, not both");
            }
            if (m.value || m.accepted) {
                part.values.push_back(m);
            }
        }
    }
    return part;
}

Json toJson(const Inspection& inspection) {
    Json characteristics = Json::array();
    for (const Characteristic& c : inspection.characteristics) {
        characteristics.push_back(toJson(c));
    }
    Json parts = Json::array();
    for (const InspectedPart& p : inspection.parts) {
        parts.push_back(toJson(p));
    }
    return Json{{"characteristics", std::move(characteristics)}, {"parts", std::move(parts)}};
}

Inspection inspectionFromJson(const Json& j) {
    if (!j.is_object()) {
        invalid("the inspection is an object");
    }
    onlyKeys(j, {"characteristics", "parts"}, "the inspection");
    Inspection inspection;
    for (const Json& c : j.value("characteristics", Json::array())) {
        inspection.characteristics.push_back(characteristicFromJson(c));
    }
    for (const Json& p : j.value("parts", Json::array())) {
        inspection.parts.push_back(inspectedPartFromJson(p));
    }
    // One of each id, and every part's values fit the plan: a verdict never reads a value the
    // plan does not take, or one of two (a value missing is fine: not measured yet).
    std::set<Uuid> ids;
    for (const Characteristic& c : inspection.characteristics) {
        if (!ids.insert(c.id).second) {
            invalid(fmt::format("two characteristics have the id {}", c.id.toString()));
        }
    }
    for (const InspectedPart& part : inspection.parts) {
        if (!ids.insert(part.id).second) {
            invalid(fmt::format("two items have the id {}", part.id.toString()));
        }
        if (const std::string problem = partProblem(inspection, part); !problem.empty()) {
            invalid(fmt::format("part '{}': {}", part.serial, problem));
        }
    }
    return inspection;
}

std::string partProblem(const Inspection& inspection, const InspectedPart& part) {
    std::set<Uuid> seen;
    for (const MeasuredValue& v : part.values) {
        const Characteristic* c = inspection.findCharacteristic(v.characteristic);
        if (!c) {
            return fmt::format("a value is for a characteristic the plan does not have ({})",
                               v.characteristic.toString());
        }
        if (!seen.insert(v.characteristic).second) {
            return fmt::format("characteristic {} has two values", c->number);
        }
        if (isNote(c->type) && v.value) {
            return fmt::format("characteristic {} is a note: it is accepted or not, with no value",
                               c->number);
        }
        if (!isNote(c->type) && v.accepted) {
            return fmt::format("characteristic {} is measured: give its value", c->number);
        }
    }
    return {};
}

std::string inspectionCsv(const Project& project) {
    const LengthUnit unit = project.displayUnit;
    const Inspection& inspection = project.inspection;
    const std::vector<const Characteristic*> plan = characteristicsByNumber(inspection);
    std::string out =
        "part,date,inspector,number,type,method,nominal,lower,upper,unit,measured,result\r\n";
    for (const InspectedPart& part : inspection.parts) {
        for (const Characteristic* c : plan) {
            const MeasuredValue* v = findValue(part, c->id);
            std::string measured;
            if (v && v->value) {
                measured = csvNumber(c->type, *v->value, unit);
            }
            std::string nominal;
            std::string lower;
            std::string upper;
            std::string unitText;
            if (!isNote(c->type)) {
                const ToleranceLimits limits = toleranceLimits(*c);
                nominal = csvNumber(c->type, c->nominal, unit);
                lower = csvNumber(c->type, limits.lower, unit);
                upper = csvNumber(c->type, limits.upper, unit);
                unitText = unitName(c->type, unit);
            }
            const Verdict verdict = judge(*c, v);
            const std::vector<std::string> fields{csvText(part.serial),
                                                  part.date,
                                                  csvText(part.inspector),
                                                  std::to_string(c->number),
                                                  std::string(toString(c->type)),
                                                  csvText(c->method),
                                                  nominal,
                                                  lower,
                                                  upper,
                                                  unitText,
                                                  measured,
                                                  verdict == Verdict::Pass   ? "pass"
                                                  : verdict == Verdict::Fail ? "fail"
                                                                             : ""};
            for (std::size_t i = 0; i < fields.size(); ++i) {
                out += (i ? "," : "") + csvField(fields[i]);
            }
            out += "\r\n";
        }
    }
    return out;
}

} // namespace ocam::document
