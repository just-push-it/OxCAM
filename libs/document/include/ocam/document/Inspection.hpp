// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Manual inspections (issue #307, DL-0124): an inspection plan of characteristics on features
// picked on the model, the parts measured against it, pass or fail for each value, and the CSV
// export. The data model is in Project.hpp (Project::inspection).

#pragma once

#include "ocam/document/Project.hpp"

#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Units.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::document {

class Document;

std::string_view toString(MeasurementType type) noexcept;
std::optional<MeasurementType> parseMeasurementType(std::string_view text) noexcept;
/// Every type, in the order the editor lists them.
const std::vector<MeasurementType>& measurementTypes();
std::string_view toString(ToleranceForm form) noexcept;
std::optional<ToleranceForm> parseToleranceForm(std::string_view text) noexcept;

/// An angle: its values are in degrees, not in a length unit.
constexpr bool isAngle(MeasurementType type) noexcept {
    return type == MeasurementType::Angle;
}
/// A note: its result is accepted or not, with no value.
constexpr bool isNote(MeasurementType type) noexcept {
    return type == MeasurementType::Note;
}
/// How many features a characteristic of the type can have: 2 for a distance (or 1, a hole's
/// depth) and an angle, else 1.
int maxFeatures(MeasurementType type) noexcept;

/// The lowest and the highest value a characteristic accepts [mm, or degrees].
struct ToleranceLimits {
    double lower = 0.0;
    double upper = 0.0;
};
ToleranceLimits toleranceLimits(const Characteristic& c) noexcept;
/// The characteristic's tolerance given in `form`, with the same limits; none when `form` cannot
/// give them (a ± of a zone not centred on the nominal, a deviation lost to rounding).
std::optional<CharacteristicTolerance> toleranceInForm(const Characteristic& c,
                                                       ToleranceForm form) noexcept;

enum class Verdict { None, Pass, Fail };
/// A value against its characteristic: Pass when lower ≤ value ≤ upper (a margin of 1e-9 for
/// rounding), or a note accepted; None when there is no value.
Verdict judge(const Characteristic& c, const MeasuredValue* value) noexcept;
/// A part: Fail when a value fails, Pass when every characteristic of the plan passes, else None.
Verdict judgePart(const Inspection& inspection, const InspectedPart& part) noexcept;
/// The part's value for a characteristic, or nullptr.
const MeasuredValue* findValue(const InspectedPart& part, const Uuid& characteristic) noexcept;

/// The number a new characteristic takes: one past the highest.
/// Drops the parts' values for `characteristic` that its type does not take (a number for a
/// note, accepted or not for a measured one), as a type change does in the same edit.
void dropUnfitValues(Inspection& inspection, const Uuid& characteristic);
/// The highest number a characteristic may have.
int mostCharacteristicNumber() noexcept;
int nextCharacteristicNumber(const Inspection& inspection) noexcept;
/// The characteristics by number, those with the same number in the plan's order.
std::vector<const Characteristic*> characteristicsByNumber(const Inspection& inspection);

/// The nominal the model gives a characteristic of `type` on `features` [mm, or degrees], or
/// none (DL-0124: diameters and radii of cylinders, circles and spheres, distances and angles
/// between planes, axes and points, a distance on one hole's wall its depth).
std::optional<double> modelNominal(const Document& doc, MeasurementType type,
                                   const std::vector<ShapeRef>& features);

/// Where a characteristic is drawn in the 3D view as a drawing dimension (#438), project frame.
struct MeasurementDimension {
    enum class Kind {
        Length,   ///< A line from `first` to `second`, drawn in the plane through them across
                  ///< `normal`.
        Diameter, ///< Across the circle about `centre` on the axis `normal`, of `radius`.
        Radius,   ///< From `centre` out to that circle, towards `first`.
        Angle,    ///< At the vertex `centre`, between its sides through `first` and `second`.
    };
    Kind kind = Kind::Length;
    Vec3 first = Vec3::Zero();
    Vec3 second = Vec3::Zero();
    Vec3 centre = Vec3::Zero();
    Vec3 normal = Vec3::UnitZ(); ///< Unit.
    double radius = 0.0;
    /// A length measured along this unit direction rather than straight from `first` to
    /// `second` (a hole's depth, whose ends sit on a cone's wall at different radii); zero:
    /// straight.
    Vec3 along = Vec3::Zero();
    bool operator==(const MeasurementDimension&) const = default;
};
/// The dimension a characteristic is drawn as, on the features it has now: a diameter or radius
/// on a round feature; a distance between two features, or along one hole's wall (its depth);
/// the angle between two. None for a note, and when the
/// features do not give one (one missing, two that are parallel for an angle, the same point).
std::optional<MeasurementDimension> measurementDimension(const Document& doc,
                                                         const Characteristic& c);

/// A value as shown and exported: in the display unit (degrees for an angle), with 3 decimals in
/// mm, 4 in inches, 2 in degrees, more when the value has them (up to 4, 5, 4), a '.' point.
std::string valueText(MeasurementType type, double value, LengthUnit unit);
/// The unit a type's values are shown in: "mm", "in" or "deg".
std::string_view unitName(MeasurementType type, LengthUnit unit) noexcept;
/// The tolerance as written on a drawing: "±0.02", "+0.05/-0.02", "9.98/10.02" (limits).
std::string toleranceText(const Characteristic& c, LengthUnit unit);

/// The project file's forms (DL-0124). The FromJson functions throw Error(InvalidArgument) with
/// a message naming what is wrong (a type, form or date not of the lists, a number below 1, too
/// many features for the type, a value of the wrong kind for its type).
Json toJson(const CharacteristicTolerance& tolerance);
CharacteristicTolerance toleranceFromJson(const Json& json);
Json toJson(const Characteristic& c);
Characteristic characteristicFromJson(const Json& json);
Json toJson(const InspectedPart& part);
InspectedPart inspectedPartFromJson(const Json& json);
Json toJson(const Inspection& inspection);
Inspection inspectionFromJson(const Json& json);

/// What is wrong with a part's values against the plan (empty: nothing): a value for a
/// characteristic the plan does not have, two values for one, a value of the wrong kind.
std::string partProblem(const Inspection& inspection, const InspectedPart& part);

/// The CSV export (DL-0124, RFC 4180, CRLF): a header, then a row per characteristic per part.
std::string inspectionCsv(const Project& project);

} // namespace ocam::document
