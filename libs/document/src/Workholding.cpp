// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Workholding.hpp"

#include "ocam/document/Document.hpp"
#include "ocam/document/Generate.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/Simulate.hpp"
#include "ocam/document/SoftJaws.hpp"
#include "ocam/document/ToolpathCache.hpp"

#include <ocam/cad/Datum.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Revolve.hpp>
#include <ocam/cad/Tessellation.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/foundation/Sha256.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/geom3d/Bvh.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/machine/Model.hpp>

#include <fmt/format.h>
#include <miniz.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <numbers>
#include <regex>
#include <set>

namespace ocam::embedded {
extern const std::string_view workholdingSchemaV8;
}

namespace ocam::document {
namespace {

// Refuse archive entries above this size (guards against decompression bombs).
constexpr mz_uint64 kMaxEntryBytes = 1ULL * 1024 * 1024 * 1024;
constexpr double kTol = 1e-6;

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

Json vec(const Vec3& v) {
    return Json::array({v.x(), v.y(), v.z()});
}

Vec3 vecFrom(const Json& j) {
    return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}

Uuid uuidFrom(const Json& j) {
    const auto id = Uuid::parse(j.get<std::string>());
    if (!id) {
        throw Error(ErrorCode::Parse, "invalid UUID: " + j.get<std::string>());
    }
    return *id;
}

struct ZipReader {
    mz_zip_archive zip{};
    ~ZipReader() { mz_zip_reader_end(&zip); }
};

struct ZipWriter {
    mz_zip_archive zip{};
    ~ZipWriter() { mz_zip_writer_end(&zip); }
};

/// The smallest and largest projection of a box's corners on a direction.
std::pair<double, double> extent(const geom3d::Aabb3& box, const Vec3& dir) {
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner((i & 1) ? box.max.x() : box.min.x(), (i & 2) ? box.max.y() : box.min.y(),
                          (i & 4) ? box.max.z() : box.min.z());
        lo = std::min(lo, corner.dot(dir));
        hi = std::max(hi, corner.dot(dir));
    }
    return {lo, hi};
}

/// The bounds of the part of a mesh's surface between two heights (WCS Z): each triangle clipped
/// to the slab. Empty when none of it is there.
geom3d::Aabb3 boundsBetween(const geom3d::Mesh& mesh, double zLow, double zHigh) {
    geom3d::Aabb3 out;
    std::vector<Vec3> poly;
    std::vector<Vec3> next;
    // Keeps the side of the plane z = h where (z - h) * side >= 0.
    const auto clip = [&](double h, double side) {
        next.clear();
        for (std::size_t i = 0; i < poly.size(); ++i) {
            const Vec3& p = poly[i];
            const Vec3& q = poly[(i + 1) % poly.size()];
            const double dp = (p.z() - h) * side;
            const double dq = (q.z() - h) * side;
            if (dp >= 0.0) {
                next.push_back(p);
            }
            if ((dp >= 0.0) != (dq >= 0.0)) {
                next.push_back(p + (q - p) * (dp / (dp - dq)));
            }
        }
        poly.swap(next);
    };
    for (const auto& t : mesh.triangles) {
        poly = {mesh.vertices[t[0]], mesh.vertices[t[1]], mesh.vertices[t[2]]};
        clip(zLow, 1.0);
        clip(zHigh, -1.0);
        for (const Vec3& p : poly) {
            out.extend(p);
        }
    }
    return out;
}

// Version 1: bodies with jaw roles, one datum frame (origin on the fixed jaw face, or midway
// between the jaw faces, at the jaw tops; X the opening direction, Z up) and an opening range.
// It becomes a moving jaw member (and its linked opposite jaw), typed datums on the jaw faces
// and tops, and one jaw holding: the stock sits exactly as it did.
void migrateFromV1(Json& doc) {
    const Json& frame = doc.at("datum");
    const Vec3 origin = vecFrom(frame.at("origin"));
    const Vec3 z = vecFrom(frame.at("z_axis")).normalized();
    Vec3 x = vecFrom(frame.at("x_axis"));
    x = (x - x.dot(z) * z).normalized();
    const bool centring = doc.value("kind", "vise") == "self_centring";
    const double modelled = doc.at("modelled_opening").get<double>();
    const double lo = doc.at("min_opening").get<double>() - modelled;
    const double hi = doc.at("max_opening").get<double>() - modelled;
    const double share = centring ? 0.5 : 1.0;

    Json members = Json::array();
    members.push_back({{"name", "Moving jaw"},
                       {"direction", vec(x)},
                       {"min_travel", share * lo},
                       {"max_travel", share * hi}});
    if (centring) {
        members.push_back({{"name", "Opposite jaw"},
                           {"direction", vec(-x)},
                           {"min_travel", share * lo},
                           {"max_travel", share * hi},
                           {"linked_to", "Moving jaw"},
                           {"ratio", 1.0}});
    }
    Json parts = Json::array();
    for (const Json& b : doc.at("bodies")) {
        const std::string role = b.at("role").get<std::string>();
        parts.push_back({{"id", b.at("id")},
                         {"name", b.value("name", "")},
                         {"sha256", b.at("sha256")},
                         {"source_path", b.value("source_path", "")},
                         {"member", role == "jaw"            ? "Moving jaw"
                                    : role == "opposite_jaw" ? "Opposite jaw"
                                                             : ""}});
    }
    auto typed = [](const char* name, const Vec3& point, const Vec3& direction,
                    const char* member) {
        return Json{{"name", name},     {"kind", "typed"},     {"shape", "plane"},
                    {"member", member}, {"point", vec(point)}, {"direction", vec(direction)}};
    };
    const char* sideFace = centring ? "Opposite jaw face" : "Fixed jaw face";
    Json datums = Json::array();
    datums.push_back(typed(sideFace, centring ? Vec3(origin - 0.5 * modelled * x) : origin, x,
                           centring ? "Opposite jaw" : ""));
    datums.push_back(typed("Moving jaw face", origin + share * modelled * x, -x, "Moving jaw"));
    datums.push_back(typed("Jaw tops", origin, z, ""));
    Json holdings = Json::array();
    holdings.push_back({{"name", "Jaws"},
                        {"kind", "jaws"},
                        {"face_a", sideFace},
                        {"face_b", "Moving jaw face"},
                        {"seat", "Jaw tops"},
                        {"grip_depth", 5.0}});
    for (const char* key :
         {"kind", "datum", "modelled_opening", "min_opening", "max_opening", "bodies"}) {
        doc.erase(key);
    }
    doc["parts"] = std::move(parts);
    doc["members"] = std::move(members);
    doc["datums"] = std::move(datums);
    doc["holdings"] = std::move(holdings);
    doc["up"] = vec(z);
}

Json signatureJson(const cad::ShapeSignature& s) {
    return {{"centroid", vec(s.centroid)}, {"direction", vec(s.direction)}, {"measure", s.measure}};
}

cad::ShapeSignature signatureFrom(const Json& j) {
    cad::ShapeSignature s;
    s.centroid = vecFrom(j.at("centroid"));
    s.direction = vecFrom(j.at("direction"));
    s.measure = j.at("measure").get<double>();
    return s;
}

const char* typeName(cad::SubShapeType t) {
    return t == cad::SubShapeType::Edge     ? "edge"
           : t == cad::SubShapeType::Vertex ? "vertex"
                                            : "face";
}

Json datumJson(const WorkholdingDatum& d) {
    Json j{{"name", d.name}, {"kind", std::string(toString(d.kind))}};
    switch (d.kind) {
    case DatumKind::Picked:
        j["part"] = d.part ? d.part->toString() : std::string();
        j["type"] = typeName(d.type);
        j["index"] = d.index;
        j["signature"] = signatureJson(d.signature);
        [[fallthrough]];
    case DatumKind::Typed:
        j["shape"] = std::string(toString(d.shape));
        j["point"] = vec(d.point);
        j["direction"] = vec(d.direction);
        if (d.kind == DatumKind::Typed) {
            j["member"] = d.member;
        }
        break;
    case DatumKind::Offset:
        j["from"] = d.from;
        j["along"] = std::string(toString(d.along));
        j["distance"] = d.distance;
        break;
    case DatumKind::Midpoint:
        j["from"] = d.from;
        j["to"] = d.to;
        break;
    }
    return j;
}

WorkholdingDatum datumFrom(const Json& j) {
    WorkholdingDatum d;
    d.name = j.at("name").get<std::string>();
    d.kind = parseDatumKind(j.at("kind").get<std::string>()).value();
    if (j.contains("part") && !j.at("part").get<std::string>().empty()) {
        d.part = uuidFrom(j.at("part"));
    }
    const std::string type = j.value("type", "face");
    d.type = type == "edge"     ? cad::SubShapeType::Edge
             : type == "vertex" ? cad::SubShapeType::Vertex
                                : cad::SubShapeType::Face;
    d.index = j.value("index", 0);
    if (j.contains("signature")) {
        d.signature = signatureFrom(j.at("signature"));
    }
    d.shape = parseDatumShape(j.value("shape", "point")).value();
    d.member = j.value("member", "");
    if (j.contains("point")) {
        d.point = vecFrom(j.at("point"));
    }
    if (j.contains("direction")) {
        d.direction = vecFrom(j.at("direction"));
    }
    d.from = j.value("from", "");
    d.to = j.value("to", "");
    d.along = parseDatumAxis(j.value("along", "z")).value();
    d.distance = j.value("distance", 0.0);
    return d;
}

const WorkholdingDatum& requireDatum(const WorkholdingTemplate& w, std::string_view name) {
    const WorkholdingDatum* d = w.findDatum(name);
    if (!d) {
        throw userError(fmt::format("workholding '{}' has no datum '{}'", w.name, name));
    }
    return *d;
}

/// The member a datum moves with, following offsets and midpoints to their first datum.
std::string datumMember(const WorkholdingTemplate& w, std::string_view name, int depth = 0) {
    const WorkholdingDatum* d = w.findDatum(name);
    if (!d || depth > 64) {
        return {};
    }
    switch (d->kind) {
    case DatumKind::Picked: {
        const WorkholdingPart* p = d->part ? w.findPart(*d->part) : nullptr;
        return p ? p->member : std::string();
    }
    case DatumKind::Typed:
        return d->member;
    default:
        return datumMember(w, d->from, depth + 1);
    }
}

/// A member any datum `name` is made from moves with (both points of a midpoint, the base of an
/// offset), or empty when it stays where it is.
std::string movingMemberOf(const WorkholdingTemplate& w, std::string_view name, int depth = 0) {
    const WorkholdingDatum* d = w.findDatum(name);
    if (!d || depth > 64) {
        return {};
    }
    if (d->kind == DatumKind::Offset || d->kind == DatumKind::Midpoint) {
        std::string m = movingMemberOf(w, d->from, depth + 1);
        if (m.empty() && d->kind == DatumKind::Midpoint) {
            m = movingMemberOf(w, d->to, depth + 1);
        }
        return m;
    }
    return datumMember(w, name, depth);
}

/// The members that move a datum: all of those of the datums it is made from.
void addMovingMembers(const WorkholdingTemplate& w, std::string_view name,
                      std::set<std::string>& out, int depth = 0) {
    const WorkholdingDatum* d = w.findDatum(name);
    if (!d || depth > 64) {
        return;
    }
    if (d->kind == DatumKind::Offset || d->kind == DatumKind::Midpoint) {
        addMovingMembers(w, d->from, out, depth + 1);
        if (d->kind == DatumKind::Midpoint) {
            addMovingMembers(w, d->to, out, depth + 1);
        }
    } else if (const std::string member = datumMember(w, name); w.findMember(member)) {
        out.insert(member);
    }
}

/// The members that move the faces of a jaw or dovetail holding.
std::set<std::string> faceMembers(const WorkholdingTemplate& w, const StockHolding& h) {
    std::set<std::string> out;
    addMovingMembers(w, h.faceA, out);
    addMovingMembers(w, h.faceB, out);
    return out;
}

DatumValue datumValue(const WorkholdingTemplate& w, std::string_view name,
                      const std::map<std::string, double>& travel, int depth) {
    if (depth > 64) {
        throw userError(fmt::format("datum '{}' of '{}' is defined from itself", name, w.name));
    }
    const WorkholdingDatum& d = requireDatum(w, name);
    auto moved = [&](const std::string& member) {
        const WorkholdingMember* m = member.empty() ? nullptr : w.findMember(member);
        const auto t = travel.find(member);
        return m && t != travel.end() ? Vec3(m->direction.normalized() * t->second)
                                      : Vec3(Vec3::Zero());
    };
    auto unit = [](const Vec3& v) {
        return v.norm() > 1e-12 ? Vec3(v.normalized()) : Vec3(Vec3::Zero());
    };
    switch (d.kind) {
    case DatumKind::Picked:
    case DatumKind::Typed: {
        const std::string member = d.kind == DatumKind::Typed ? d.member : datumMember(w, d.name);
        return {d.point + moved(member), unit(d.direction)};
    }
    case DatumKind::Offset: {
        const DatumValue from = datumValue(w, d.from, travel, depth + 1);
        const Vec3 axis = d.along == DatumAxis::X   ? Vec3::UnitX()
                          : d.along == DatumAxis::Y ? Vec3::UnitY()
                          : d.along == DatumAxis::Z ? Vec3::UnitZ()
                                                    : from.direction;
        if (axis.norm() < 1e-12) {
            throw userError(fmt::format("datum '{}' of '{}' moves along the direction of '{}', "
                                        "which has none",
                                        d.name, w.name, d.from));
        }
        return {from.point + d.distance * axis, from.direction};
    }
    case DatumKind::Midpoint: {
        const DatumValue a = datumValue(w, d.from, travel, depth + 1);
        const DatumValue b = datumValue(w, d.to, travel, depth + 1);
        return {0.5 * (a.point + b.point), a.direction};
    }
    }
    return {};
}

/// The parts of a placed workholding.
std::vector<PosedPart> posedParts(const WorkholdingTemplate& w, const Transform3& toWcs,
                                  const std::map<std::string, double>& travel) {
    std::vector<PosedPart> out;
    for (const WorkholdingPart& p : w.parts) {
        Transform3 move = Transform3::Identity();
        if (const WorkholdingMember* m = p.member.empty() ? nullptr : w.findMember(p.member)) {
            const auto t = travel.find(p.member);
            move.translation() = m->direction.normalized() * (t == travel.end() ? 0.0 : t->second);
        }
        out.push_back({p.id, p.name, p.sha256, p.member, p.colour, p.collides, p.shown,
                       toWcs * move, std::nullopt, std::nullopt, 0});
    }
    return out;
}

using OpeningFn = std::function<double(const std::map<std::string, double>&)>;

/// The member that drives an opening and how much the opening changes per millimetre of its
/// travel: the member that moves on its own and changes the opening, preferably the one `prefer`
/// moves with (its leader when it follows another). Nullopt when no member changes it.
struct Driver {
    std::string member;
    double slope = 0.0; ///< Opening change per mm of the member's travel.
};
std::optional<Driver> driverOf(const WorkholdingTemplate& w,
                               const std::map<std::string, double>& own, const std::string& prefer,
                               const OpeningFn& opening) {
    std::vector<std::string> candidates;
    if (!prefer.empty()) {
        candidates.push_back(prefer);
    }
    for (const WorkholdingMember& m : w.members) {
        if (m.linkedTo.empty() && m.name != prefer) {
            candidates.push_back(m.name);
        }
    }
    const double now = opening(memberTravels(w, own));
    for (std::string driver : candidates) {
        if (const WorkholdingMember* m = w.findMember(driver); m && !m->linkedTo.empty()) {
            driver = m->linkedTo;
        }
        const double start = own.contains(driver) ? own.at(driver) : 0.0;
        std::map<std::string, double> probe = own;
        probe[driver] = start + 1.0;
        const double k = opening(memberTravels(w, probe)) - now;
        if (std::abs(k) >= 1e-9) {
            return Driver{driver, k};
        }
    }
    return std::nullopt;
}

/// Closes the members on an opening: `opening(travel)` is the opening with the members at
/// travel (memberTravels). The driving member (driverOf) is set so the opening is `target`;
/// nothing moves when none drives it and the opening already is the target.
std::map<std::string, double> closeOn(const WorkholdingTemplate& w,
                                      const std::map<std::string, double>& own, double target,
                                      const std::string& prefer, const OpeningFn& opening,
                                      const std::string& what) {
    const double now = opening(memberTravels(w, own));
    if (const auto d = driverOf(w, own, prefer, opening)) {
        std::map<std::string, double> closed = own;
        closed[d->member] =
            (own.contains(d->member) ? own.at(d->member) : 0.0) + (target - now) / d->slope;
        return memberTravels(w, closed);
    }
    if (std::abs(target - now) > kTol) {
        throw userError(fmt::format("no member of '{}' moves {}: they stay {:.3f} mm apart, not "
                                    "{:.3f} mm",
                                    w.name, what, now, target));
    }
    return memberTravels(w, own);
}

Vec3 upOf(const WorkholdingTemplate& w) {
    if (w.up.norm() < 1e-9) {
        throw userError(fmt::format("workholding '{}' has no up direction", w.name));
    }
    return w.up.normalized();
}

/// A chuck's axis: its point where the axis crosses the plane of the seat (the front of the
/// jaws), its direction out of the chuck (the seat's side).
struct ChuckAxis {
    Vec3 point = Vec3::Zero();
    Vec3 direction = Vec3::UnitZ();
};
ChuckAxis chuckAxis(const WorkholdingTemplate& w, const StockHolding& h,
                    const std::map<std::string, double>& travel) {
    const DatumValue a = datumAt(w, h.axis, travel);
    const DatumValue seat = datumAt(w, h.seat, travel);
    if (a.direction.norm() < kTol) {
        throw userError(fmt::format("the axis '{}' of '{}' has no direction: pick a round face of "
                                    "the chuck",
                                    h.axis, w.name));
    }
    Vec3 d = a.direction.normalized();
    if (seat.direction.dot(d) < 0.0) {
        d = -d;
    }
    return {a.point + (seat.point - a.point).dot(d) * d, d};
}

/// The radial direction from a chuck's axis to its gripping face A, and the radius gripped.
std::pair<Vec3, double> chuckRadial(const WorkholdingTemplate& w, const StockHolding& h,
                                    const std::map<std::string, double>& travel) {
    const ChuckAxis axis = chuckAxis(w, h, travel);
    Vec3 r = datumAt(w, h.faceA, travel).point - axis.point;
    r -= r.dot(axis.direction) * axis.direction;
    if (r.norm() < kTol) {
        throw userError(fmt::format("the gripping face '{}' of '{}' is on its axis: pick a jaw's "
                                    "gripping face",
                                    h.faceA, w.name));
    }
    return {r.normalized(), r.norm()};
}

/// The face whose member drives a holding's opening: a jaw holding's moving face B, a chuck's
/// gripping face. A dovetail with flank B fixed closes by flank A (DL-0127).
const std::string& drivingFace(const StockHolding& h) {
    if (h.kind == HoldingKind::Dovetail && h.fixedFlank == FixedFlank::FlankB) {
        return h.faceA;
    }
    return h.kind == HoldingKind::Chuck ? h.faceA : h.faceB;
}

/// What a datum is, through the datums it is made from.
DatumShape shapeOf(const WorkholdingTemplate& w, std::string_view name, int depth = 0) {
    const WorkholdingDatum* d = w.findDatum(name);
    if (!d || depth > 64) {
        return DatumShape::Point;
    }
    const bool made = d->kind == DatumKind::Offset || d->kind == DatumKind::Midpoint;
    return made ? shapeOf(w, d->from, depth + 1) : d->shape;
}

/// The way across a gap from face A, square to it and to up, on the side `line` (from A's middle
/// to B's, square to up) points to. The line itself where the faces are opposite each other, or
/// where A is no flat face to be square to.
Vec3 squareAcross(const Vec3& normalA, DatumShape shapeA, const Vec3& line, const Vec3& up) {
    const Vec3 along = line.normalized();
    Vec3 n = normalA - normalA.dot(up) * up;
    if (shapeA != DatumShape::Plane || n.norm() < kTol) {
        return along;
    }
    n.normalize();
    if (n.dot(line) < -kTol) {
        n = -n;
    }
    return (n - along).norm() < kTol ? along : n;
}

/// A jaw or dovetail holding's X axis: across the gap from face A towards face B, square to face
/// A and to up. A chuck's: from its axis towards face A.
Vec3 holdingAxis(const WorkholdingTemplate& w, const StockHolding& h,
                 const std::map<std::string, double>& travel) {
    if (h.kind == HoldingKind::Chuck) {
        return chuckRadial(w, h, travel).first;
    }
    const Vec3 up = upOf(w);
    const DatumValue pa = datumAt(w, h.faceA, travel);
    const DatumValue pb = datumAt(w, h.faceB, travel);
    Vec3 d = pb.point - pa.point;
    d -= d.dot(up) * up;
    if (h.kind == HoldingKind::Dovetail) {
        // Square to flank A's plane, not along the line between the flanks' middles: a flank
        // shorter than the other along the dovetail has its middle elsewhere along it.
        Vec3 n = pa.direction - pa.direction.dot(up) * up;
        if (n.norm() > 1e-6) {
            n.normalize();
            return n.dot(d) < 0.0 ? Vec3(-n) : n;
        }
    }
    if (d.norm() < kTol) {
        d = pa.direction - pa.direction.dot(up) * up;
    }
    if (d.norm() < kTol) {
        throw userError(fmt::format("the faces '{}' and '{}' of '{}' have no gap across them",
                                    h.faceA, h.faceB, w.name));
    }
    // Not along the line between the middles: jaw faces that are not opposite each other would
    // turn the stock (#569).
    return squareAcross(pa.direction, shapeOf(w, h.faceA), d, up);
}

/// Where a dovetail flank's plane crosses the seat plane, along the holding's X axis `aT`.
double flankAt(const WorkholdingTemplate& w, const StockHolding& h, const Vec3& aT,
               const std::string& flank, const std::map<std::string, double>& travel) {
    const Vec3 up = upOf(w);
    const Vec3 bT = up.cross(aT);
    const DatumValue f = datumAt(w, flank, travel);
    const double seat = datumAt(w, h.seat, travel).point.dot(up);
    const double an = aT.dot(f.direction);
    if (std::abs(an) < 1e-6) {
        throw userError(fmt::format("the flank '{}' of '{}' runs across the dovetail: pick a "
                                    "flank face",
                                    flank, w.name));
    }
    return (f.point.dot(f.direction) - f.point.dot(bT) * bT.dot(f.direction) -
            seat * up.dot(f.direction)) /
           an;
}

/// The opening of a jaw holding (between the faces along `aT`), a dovetail (between the flanks
/// at the seat) or a chuck (the diameter gripped).
double openingWith(const WorkholdingTemplate& w, const StockHolding& h, const Vec3& aT,
                   const std::map<std::string, double>& travel) {
    if (h.kind == HoldingKind::Chuck) {
        return 2.0 * chuckRadial(w, h, travel).second;
    }
    if (h.kind == HoldingKind::Dovetail) {
        return flankAt(w, h, aT, h.faceB, travel) - flankAt(w, h, aT, h.faceA, travel);
    }
    if (h.kind != HoldingKind::Jaws) {
        throw userError(fmt::format("the holding '{}' of '{}' has no opening", h.name, w.name));
    }
    return (datumAt(w, h.faceB, travel).point - datumAt(w, h.faceA, travel).point).dot(aT);
}

/// A jaw set on a chuck's master jaw 1 (DL-0069): its coordinates -> the chuck's template
/// coordinates, for master jaw 1's travel. Radii are measured from the chuck's axis along master
/// jaw 1's radial direction, heights along the axis out of the chuck.
struct JawGeometry {
    Vec3 axisPoint = Vec3::Zero();
    Vec3 axis = Vec3::UnitZ();     ///< Out of the chuck.
    Vec3 radial = Vec3::UnitX();   ///< Master jaw 1's way out from the axis.
    Vec3 seat0 = Vec3::Zero();     ///< Its seat datum at travel 0.
    Vec3 seatPerMm = Vec3::Zero(); ///< ... and how it moves per mm of travel.
    Mat3 turn = Mat3::Identity();  ///< The jaw's coordinates turned onto the master jaw.
    Vec3 jawSeat = Vec3::Zero();   ///< The jaw set's seat point, its own coordinates.

    Transform3 jawToTemplate(double travel) const {
        Transform3 xf = Transform3::Identity();
        xf.linear() = turn;
        xf.translation() = seat0 + seatPerMm * travel - turn * jawSeat;
        return xf;
    }
    double radius(const Vec3& jawPoint, double travel) const {
        return (jawToTemplate(travel) * jawPoint - axisPoint).dot(radial);
    }
    double height(const Vec3& jawPoint, double travel) const {
        return (jawToTemplate(travel) * jawPoint - axisPoint).dot(axis);
    }
    double radiusPerMm() const { return seatPerMm.dot(radial); }
};

JawGeometry jawGeometry(const WorkholdingTemplate& w, const StockHolding& h,
                        const WorkholdingTemplate& js, const JawOption& option) {
    const JawMount& mount = *w.jawMount;
    JawGeometry g;
    const ChuckAxis ax = chuckAxis(w, h, memberTravels(w, {}));
    g.axisPoint = ax.point;
    g.axis = ax.direction;
    const WorkholdingMember* m1 = w.findMember("Jaw 1");
    if (!m1) {
        throw userError(fmt::format("'{}' has no master jaw 'Jaw 1' for jaws to go on", w.name));
    }
    const Vec3 s0 = datumAt(w, mount.seat, memberTravels(w, {{"Jaw 1", 0.0}})).point;
    const Vec3 s1 = datumAt(w, mount.seat, memberTravels(w, {{"Jaw 1", 1.0}})).point;
    g.seat0 = s0;
    g.seatPerMm = s1 - s0;
    Vec3 r = s0 - ax.point;
    r -= r.dot(g.axis) * g.axis;
    if (r.norm() < kTol) {
        throw userError(fmt::format("the jaw seat '{}' of '{}' is on its axis: put it on master "
                                    "jaw 1",
                                    mount.seat, w.name));
    }
    g.radial = r.normalized();
    if (std::abs(g.radiusPerMm()) < 1e-9) {
        throw userError(
            fmt::format("master jaw 1 of '{}' does not move its jaw seat in or out", w.name));
    }
    const DatumValue seat = datumAt(js, option.seat, {});
    if (seat.direction.norm() < kTol) {
        throw userError(fmt::format("the seat '{}' of jaw set '{}' needs a direction: out of the "
                                    "chuck",
                                    option.seat, js.name));
    }
    const Vec3 u = seat.direction.normalized();
    Vec3 in = option.inward - option.inward.dot(u) * u;
    if (in.norm() < kTol) {
        throw userError(fmt::format("jaw set '{}': the way in towards the chuck's axis runs along "
                                    "its seat's direction",
                                    js.name));
    }
    in.normalize();
    Mat3 own;
    own << u, in, u.cross(in);
    const Vec3 inT = -g.radial;
    Mat3 to;
    to << g.axis, inT, g.axis.cross(inT);
    g.turn = to * own.transpose();
    g.jawSeat = seat.point;
    return g;
}

/// Whether a jaw step's gripping face faces the axis (grips an outside diameter).
bool gripsOutside(const JawGeometry& g, const WorkholdingTemplate& js, const JawStep& step) {
    const DatumValue grip = datumAt(js, step.grip, {});
    if (grip.direction.norm() < kTol) {
        throw userError(fmt::format("the gripping face '{}' of jaw set '{}' needs its normal",
                                    step.grip, js.name));
    }
    return (g.turn * grip.direction).dot(g.radial) < 0.0;
}

/// A turn of the chuck's template about its axis taking master jaw 1 to master jaw `k`.
Transform3 masterTurn(const WorkholdingTemplate& w, const JawGeometry& g, int k) {
    const WorkholdingMember* m = w.findMember(fmt::format("Jaw {}", k));
    Vec3 r = m->direction - m->direction.dot(g.axis) * g.axis;
    if (r.norm() < kTol) {
        return Transform3::Identity();
    }
    r.normalize();
    const double angle = std::atan2(g.radial.cross(r).dot(g.axis), g.radial.dot(r));
    return Eigen::Translation3d(g.axisPoint) * Eigen::AngleAxisd(angle, g.axis) *
           Eigen::Translation3d(-g.axisPoint);
}

} // namespace

namespace {
constexpr std::pair<FixtureType, std::string_view> kFixtureTypes[] = {
    {FixtureType::Vise, "vise"},         {FixtureType::SelfCentringVise, "self_centring_vise"},
    {FixtureType::Dovetail, "dovetail"}, {FixtureType::Seat, "seat"},
    {FixtureType::Chuck, "chuck"},       {FixtureType::Collet, "collet"},
    {FixtureType::Custom, "custom"},
};
} // namespace

std::string_view toString(FixtureType type) noexcept {
    for (const auto& [t, name] : kFixtureTypes) {
        if (t == type) {
            return name;
        }
    }
    return "custom";
}

std::optional<FixtureType> fixtureTypeFrom(std::string_view name) noexcept {
    for (const auto& [t, n] : kFixtureTypes) {
        if (n == name) {
            return t;
        }
    }
    return std::nullopt;
}

const FormatSpec& workholdingFormat() {
    static const FormatSpec spec = [] {
        FormatSpec s{"oxcam.workholding", kWorkholdingVersion, {}, {"opencam.workholding"}};
        s.migrations[1] = migrateFromV1;
        s.migrations[2] = [](Json&) {
        }; // version 3 adds chucks
        // Version 4 adds jaw mounts and jaw sets: a chuck of version 3 keeps its own jaws, which
        // its setups go on using (DL-0069).
        s.migrations[3] = [](Json&) {
        };
        // Version 5 adds a dovetail's fixed flank and centre (DL-0127): a dovetail of version 4
        // has neither, and holds the tenon's middle between its flanks as before.
        s.migrations[4] = [](Json&) {
        };
        // Version 6 adds a vise's bed and parallels (DL-0144): one of version 5 has neither, and
        // its setups go on typing their grip depth.
        s.migrations[5] = [](Json&) {
        };
        // Version 7 adds a vise's soft jaws (DL-0145): one of version 6 has none.
        s.migrations[6] = [](Json&) {
        };
        // Version 8 adds what a vise's soft jaws start with (#578): those of version 7 start with
        // OxCAM's own.
        s.migrations[7] = [](Json&) {
        };
        return s;
    }();
    return spec;
}

const SchemaValidator& workholdingSchema() {
    static const SchemaValidator validator(
        parseJson(embedded::workholdingSchemaV8, "workholding.v8.schema.json"));
    return validator;
}

Json toJson(const WorkholdingTemplate& w) {
    Json parts = Json::array();
    for (const WorkholdingPart& p : w.parts) {
        parts.push_back({{"id", p.id.toString()},
                         {"name", p.name},
                         {"sha256", p.sha256},
                         {"source_path", p.sourcePath},
                         {"member", p.member},
                         {"colour", fmt::format("#{:06X}", p.colour & 0xFFFFFFu)},
                         {"collides", p.collides},
                         {"shown", p.shown}});
        if (p.topJaw) {
            parts.back()["top_jaw"] = true;
        }
    }
    Json members = Json::array();
    for (const WorkholdingMember& m : w.members) {
        Json j{{"name", m.name},
               {"direction", vec(m.direction)},
               {"min_travel", m.minTravel},
               {"max_travel", m.maxTravel}};
        if (!m.linkedTo.empty()) {
            j["linked_to"] = m.linkedTo;
            j["ratio"] = m.ratio;
        }
        members.push_back(std::move(j));
    }
    Json datums = Json::array();
    for (const WorkholdingDatum& d : w.datums) {
        datums.push_back(datumJson(d));
    }
    Json holdings = Json::array();
    for (const StockHolding& h : w.holdings) {
        Json j{{"name", h.name}, {"kind", std::string(toString(h.kind))}, {"seat", h.seat}};
        switch (h.kind) {
        case HoldingKind::Jaws:
            j["face_a"] = h.faceA;
            j["face_b"] = h.faceB;
            j["grip_depth"] = h.gripDepth;
            if (!h.bed.empty()) {
                j["bed"] = h.bed;
            }
            break;
        case HoldingKind::Dovetail:
            j["face_a"] = h.faceA;
            j["face_b"] = h.faceB;
            j["depth"] = h.depth;
            j["tenon_width"] = h.tenonWidth;
            // Written only when there: fixtures without them are written as before (DL-0113).
            if (h.floorDepth > 0.0) {
                j["floor_depth"] = h.floorDepth;
            }
            if (h.floorClearance != StockHolding().floorClearance) {
                j["floor_clearance"] = h.floorClearance;
            }
            if (!h.slotOffsets.empty() || h.slotWidth > 0.0) {
                j["slot_width"] = h.slotWidth;
                j["slot_offsets"] = h.slotOffsets;
                if (std::any_of(h.slotAcross.begin(), h.slotAcross.end(),
                                [](double v) { return v != 0.0; })) {
                    j["slot_across"] = h.slotAcross;
                }
            }
            // Written only when set: a self-centring dovetail without a centre as before.
            if (h.fixedFlank != FixedFlank::None) {
                j["fixed_flank"] = h.fixedFlank == FixedFlank::FlankA ? "a" : "b";
            }
            if (!h.centre.empty()) {
                j["centre"] = h.centre;
            }
            break;
        case HoldingKind::Seat:
            j["x_datum"] = h.xDatum;
            j["anchor"] = Json::array({h.anchor[0], h.anchor[1], h.anchor[2]});
            break;
        case HoldingKind::Chuck:
            j["axis"] = h.axis;
            j["face_a"] = h.faceA;
            j["grip_depth"] = h.gripDepth;
            j["min_diameter"] = h.minDiameter;
            j["max_diameter"] = h.maxDiameter;
            break;
        }
        holdings.push_back(std::move(j));
    }
    Json doc{{"format", workholdingFormat().format},
             {"version", kWorkholdingVersion},
             {"units", "mm"},
             {"id", w.id.toString()},
             {"name", w.name},
             {"description", w.description},
             {"parts", std::move(parts)},
             {"members", std::move(members)},
             {"datums", std::move(datums)},
             {"holdings", std::move(holdings)},
             {"up", vec(w.up)}};
    if (!w.mount.empty()) {
        doc["mount"] = w.mount;
    }
    if (w.parallels != Parallels{}) {
        doc["parallels"] = Json{{"increment", w.parallels.increment},
                                {"thicknesses", w.parallels.thicknesses},
                                {"length", w.parallels.length}};
    }
    if (w.softJaws) {
        doc["soft_jaws"] = true;
    }
    Json start = Json::object();
    if (w.softJawGap) {
        start["gap"] = *w.softJawGap;
    }
    if (w.softJawClearance != 0.0) {
        start["clearance"] = w.softJawClearance;
    }
    if (w.softJawRelief != 0.0) {
        start["corner_relief"] = w.softJawRelief;
    }
    if (!start.empty()) {
        doc["soft_jaws_start"] = std::move(start);
    }
    if (w.type) {
        doc["type"] = std::string(toString(*w.type));
    }
    if (const auto& m = w.jawMount) {
        doc["jaw_mount"] = {{"interface", m->interfaceName}, {"seat", m->seat}};
    }
    if (const auto& s = w.jawSet) {
        Json options = Json::array();
        for (const JawOption& o : s->options) {
            Json steps = Json::array();
            for (const JawStep& st : o.steps) {
                steps.push_back({{"name", st.name}, {"grip", st.grip}, {"stop", st.stop}});
            }
            options.push_back({{"name", o.name},
                               {"seat", o.seat},
                               {"inward", vec(o.inward)},
                               {"steps", std::move(steps)}});
        }
        doc["jaw_set"] = {{"interface", s->interfaceName},
                          {"kind", s->kind == JawSet::Kind::Hard ? "hard" : "soft"},
                          {"options", std::move(options)}};
        if (!s->front.empty()) {
            doc["jaw_set"]["front"] = s->front;
        }
    }
    return doc;
}

WorkholdingTemplate workholdingFromJson(Json doc, std::string_view sourceName) {
    workholdingFormat().upgrade(doc, sourceName);
    workholdingSchema().validate(doc, sourceName);
    try {
        WorkholdingTemplate w;
        w.id = uuidFrom(doc.at("id"));
        w.name = doc.at("name").get<std::string>();
        w.description = doc.value("description", "");
        for (const Json& j : doc.at("parts")) {
            WorkholdingPart p;
            p.id = uuidFrom(j.at("id"));
            p.name = j.value("name", "");
            p.sha256 = j.at("sha256").get<std::string>();
            p.sourcePath = j.value("source_path", "");
            p.member = j.value("member", "");
            if (j.contains("colour")) {
                p.colour = static_cast<std::uint32_t>(
                    std::stoul(j.at("colour").get<std::string>().substr(1), nullptr, 16));
            }
            p.collides = j.value("collides", true);
            p.shown = j.value("shown", true);
            p.topJaw = j.value("top_jaw", false);
            w.parts.push_back(std::move(p));
        }
        for (const Json& j : doc.value("members", Json::array())) {
            WorkholdingMember m;
            m.name = j.at("name").get<std::string>();
            m.direction = vecFrom(j.at("direction"));
            m.minTravel = j.at("min_travel").get<double>();
            m.maxTravel = j.at("max_travel").get<double>();
            m.linkedTo = j.value("linked_to", "");
            m.ratio = j.value("ratio", 1.0);
            w.members.push_back(std::move(m));
        }
        for (const Json& j : doc.value("datums", Json::array())) {
            w.datums.push_back(datumFrom(j));
        }
        if (doc.contains("parallels")) {
            const Json& j = doc.at("parallels");
            w.parallels.increment = j.at("increment").get<double>();
            w.parallels.thicknesses = j.value("thicknesses", w.parallels.thicknesses);
            w.parallels.length = j.value("length", w.parallels.length);
        }
        w.softJaws = doc.value("soft_jaws", false);
        const Json start = doc.value("soft_jaws_start", Json::object());
        if (start.contains("gap")) {
            w.softJawGap = start.at("gap").get<double>();
        }
        w.softJawClearance = start.value("clearance", 0.0);
        w.softJawRelief = start.value("corner_relief", 0.0);
        for (const Json& j : doc.at("holdings")) {
            StockHolding h;
            h.name = j.at("name").get<std::string>();
            h.kind = parseHoldingKind(j.at("kind").get<std::string>()).value();
            h.faceA = j.value("face_a", "");
            h.faceB = j.value("face_b", "");
            h.seat = j.value("seat", "");
            h.xDatum = j.value("x_datum", "");
            h.axis = j.value("axis", "");
            h.minDiameter = j.value("min_diameter", h.minDiameter);
            h.maxDiameter = j.value("max_diameter", h.maxDiameter);
            h.gripDepth = j.value("grip_depth", h.gripDepth);
            // A record with a floor and no depth: none typed, the tenon is from the floor.
            h.depth = j.value("depth", j.contains("floor_depth") ? 0.0 : h.depth);
            h.tenonWidth = j.value("tenon_width", h.tenonWidth);
            h.slotWidth = j.value("slot_width", h.slotWidth);
            // "slot_depth" of files from before a slot was always as deep as the tenon: not used.
            h.slotOffsets = j.value("slot_offsets", h.slotOffsets);
            h.slotAcross = j.value("slot_across", h.slotAcross);
            h.floorDepth = j.value("floor_depth", h.floorDepth);
            h.floorClearance = j.value("floor_clearance", h.floorClearance);
            if (const std::string fixed = j.value("fixed_flank", ""); !fixed.empty()) {
                h.fixedFlank = fixed == "a" ? FixedFlank::FlankA : FixedFlank::FlankB;
            }
            h.centre = j.value("centre", "");
            h.bed = j.value("bed", "");
            if (j.contains("anchor")) {
                for (int k = 0; k < 3; ++k) {
                    h.anchor[static_cast<std::size_t>(k)] = j.at("anchor").at(k).get<int>();
                }
            }
            if (h.kind == HoldingKind::Chuck && !j.contains("max_diameter")) {
                // An earlier draft: a collet gripped stock up to `grip_range` (none: 0) smaller
                // than its bore as modelled.
                try {
                    if (!openingRange(w, h, {})) {
                        h.maxDiameter = holdingOpening(w, h, memberTravels(w, {}));
                        h.minDiameter = std::max(0.0, h.maxDiameter - j.value("grip_range", 0.0));
                    }
                } catch (const Error&) {
                    // Its datums are broken: validate() names them.
                }
            }
            w.holdings.push_back(std::move(h));
        }
        w.mount = doc.value("mount", "");
        if (doc.contains("type")) {
            w.type = fixtureTypeFrom(doc.at("type").get<std::string>());
        }
        if (doc.contains("up")) {
            w.up = vecFrom(doc.at("up"));
        }
        if (doc.contains("jaw_mount")) {
            const Json& m = doc.at("jaw_mount");
            // An earlier draft's "pitch" and "positions" are not read.
            w.jawMount =
                JawMount{m.at("interface").get<std::string>(), m.at("seat").get<std::string>()};
        }
        if (doc.contains("jaw_set")) {
            const Json& s = doc.at("jaw_set");
            JawSet set;
            set.interfaceName = s.at("interface").get<std::string>();
            set.kind =
                s.at("kind").get<std::string>() == "soft" ? JawSet::Kind::Soft : JawSet::Kind::Hard;
            set.front = s.value("front", "");
            const auto option = [](const Json& o, std::string name) {
                JawOption out;
                out.name = std::move(name);
                out.seat = o.at("seat").get<std::string>();
                out.inward = vecFrom(o.at("inward"));
                for (const Json& st : o.at("steps")) {
                    out.steps.push_back({st.at("name").get<std::string>(),
                                         st.at("grip").get<std::string>(),
                                         st.at("stop").get<std::string>()});
                }
                return out;
            };
            if (s.contains("options")) {
                for (const Json& o : s.at("options")) {
                    set.options.push_back(option(o, o.at("name").get<std::string>()));
                }
            } else {
                // An earlier draft: one way on, its seat and steps on the set.
                set.options.push_back(option(s, "Normal"));
            }
            w.jawSet = std::move(set);
        }
        return w;
    } catch (const Json::exception& e) {
        throw Error(ErrorCode::Parse, fmt::format("{}: {}", sourceName, e.what()));
    } catch (const std::bad_optional_access&) {
        throw Error(ErrorCode::Parse, fmt::format("{}: unknown enumeration value", sourceName));
    } catch (const std::logic_error& e) {
        throw Error(ErrorCode::Parse, fmt::format("{}: {}", sourceName, e.what()));
    }
}

WorkholdingPart addWorkholdingPart(WorkholdingPackage& package, std::string name,
                                   const cad::Model& model, std::string sourcePath) {
    std::string bytes = model.exportStepData();
    WorkholdingPart part;
    part.name = std::move(name);
    part.sha256 = sha256Hex(bytes);
    part.sourcePath = std::move(sourcePath);
    package.files.emplace(part.sha256, std::move(bytes));
    package.workholding.parts.push_back(part);
    return part;
}

void removeWorkholdingPart(WorkholdingPackage& package, const Uuid& part) {
    std::vector<WorkholdingPart>& parts = package.workholding.parts;
    const auto it =
        std::find_if(parts.begin(), parts.end(), [&](const auto& p) { return p.id == part; });
    if (it == parts.end()) {
        throw userError("the part to remove is not in the workholding");
    }
    const std::string sha = it->sha256;
    parts.erase(it);
    if (std::none_of(parts.begin(), parts.end(), [&](const auto& p) { return p.sha256 == sha; })) {
        package.files.erase(sha);
    }
    std::erase_if(package.workholding.datums,
                  [&](const WorkholdingDatum& d) { return d.part && *d.part == part; });
}

WorkholdingPart mergeWorkholdingParts(WorkholdingPackage& package, const std::vector<Uuid>& ids,
                                      std::string name, const PartModelFn& modelOf) {
    if (ids.size() < 2) {
        throw userError("choose two or more parts to merge");
    }
    std::vector<cad::Model> models;
    for (const Uuid& id : ids) {
        const WorkholdingPart* p = package.workholding.findPart(id);
        if (!p) {
            throw userError("a part to merge is not in the workholding");
        }
        const cad::Model* m = modelOf(*p);
        if (!m) {
            throw userError(fmt::format("the part '{}' is not loaded", p->name));
        }
        models.push_back(*m);
    }
    const WorkholdingPart first = *package.workholding.findPart(ids.front());
    WorkholdingPart merged =
        addWorkholdingPart(package, std::move(name), cad::compound(models), first.sourcePath);
    merged.member = first.member;
    merged.colour = first.colour;
    merged.collides = first.collides;
    merged.shown = first.shown;
    // In the first part's place.
    std::vector<WorkholdingPart>& parts = package.workholding.parts;
    parts.pop_back();
    const auto at =
        std::find_if(parts.begin(), parts.end(), [&](const auto& p) { return p.id == first.id; });
    parts.insert(at, merged);
    for (const Uuid& id : ids) {
        removeWorkholdingPart(package, id);
    }
    return merged;
}

std::vector<SolidPart> solidPartsFrom(const std::vector<ImportedPart>& parts,
                                      const std::vector<std::string>& groups) {
    if (groups.size() != parts.size()) {
        throw Error(ErrorCode::InvalidArgument, "one group per part");
    }
    std::vector<std::string> order;
    std::map<std::string, std::vector<cad::Model>> models;
    std::map<std::string, std::optional<std::uint32_t>> colours;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const std::string& group = groups[i];
        if (group.empty()) {
            continue;
        }
        const ImportedPart& p = parts[i];
        if (p.mesh || p.model.isNull()) {
            throw Error(
                ErrorCode::InvalidArgument,
                fmt::format("'{}' is a mesh: workholding parts come from STEP files", p.name));
        }
        auto [it, added] = models.try_emplace(group);
        if (added) {
            order.push_back(group);
        }
        it->second.push_back(p.model);
        if (!colours[group] && p.colour) {
            colours[group] = p.colour;
        }
    }
    std::vector<SolidPart> out;
    for (const std::string& group : order) {
        const auto& m = models[group];
        out.push_back({group, m.size() == 1 ? m.front() : cad::compound(m), colours[group]});
    }
    return out;
}

WorkholdingDatum pickedDatum(std::string name, const WorkholdingPart& part, const cad::Model& model,
                             cad::SubShapeType type, int index, const std::optional<Vec3>& onFace) {
    const cad::DatumGeometry g = onFace && type == cad::SubShapeType::Face
                                     ? cad::pointOnFace(model, index, *onFace)
                                     : cad::datumGeometry(model, type, index);
    WorkholdingDatum d;
    d.name = std::move(name);
    d.kind = DatumKind::Picked;
    d.part = part.id;
    d.type = type;
    d.index = index;
    d.signature = cad::signatureOf(model, type, index);
    d.shape = g.shape == cad::DatumGeometry::Shape::Plane  ? DatumShape::Plane
              : g.shape == cad::DatumGeometry::Shape::Axis ? DatumShape::Axis
              : g.shape == cad::DatumGeometry::Shape::Line ? DatumShape::Line
                                                           : DatumShape::Point;
    d.point = g.point;
    d.direction = g.direction;
    return d;
}

Vec3 modelAxis(int index) {
    static const Vec3 axes[] = {Vec3::UnitX(),  -Vec3::UnitX(), Vec3::UnitY(),
                                -Vec3::UnitY(), Vec3::UnitZ(),  -Vec3::UnitZ()};
    return axes[std::clamp(index, 0, 5)];
}

int modelAxisIndex(const Vec3& direction) {
    if (direction.norm() < 1e-12) {
        return -1;
    }
    const Vec3 d = direction.normalized();
    for (int i = 0; i < 6; ++i) {
        if ((d - modelAxis(i)).norm() < 1e-6) {
            return i;
        }
    }
    return -1;
}

std::string modelDirectionText(const Vec3& direction) {
    static const char* names[] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
    if (const int i = modelAxisIndex(direction); i >= 0) {
        return names[i];
    }
    const Vec3 d = direction.norm() > 1e-12 ? Vec3(direction.normalized()) : direction;
    auto n = [](double v) {
        const double r = std::round(v * 1000.0) / 1000.0;
        return fmt::format("{:g}", r == 0.0 ? 0.0 : r);
    };
    return fmt::format("{}, {}, {}", n(d.x()), n(d.y()), n(d.z()));
}

std::optional<Vec3> upFromDatum(const WorkholdingDatum& datum, bool flip) {
    if (datum.direction.norm() < kTol) {
        return std::nullopt;
    }
    Vec3 d = datum.direction.normalized();
    // A face's normal points out of the material; an axis or a line has no side of its own.
    if (flip) {
        d = -d;
    }
    return d;
}

UpSnap snapUp(const Vec3& direction, double snapDegrees) {
    UpSnap s;
    if (direction.norm() < 1e-12) {
        return s;
    }
    const Vec3 d = direction.normalized();
    double best = -2.0;
    for (int i = 0; i < 6; ++i) {
        const double c = d.dot(modelAxis(i));
        if (c > best) {
            best = c;
            s.axis = i;
        }
    }
    s.degrees = std::acos(std::clamp(best, -1.0, 1.0)) * 180.0 / std::numbers::pi;
    s.snapped = s.degrees <= snapDegrees;
    return s;
}

std::optional<UpMismatch> upMismatch(const WorkholdingTemplate& w, double toleranceDegrees) {
    if (w.up.norm() < 1e-12) {
        return std::nullopt;
    }
    const Vec3 up = w.up.normalized();
    for (const StockHolding& h : w.holdings) {
        if (h.seat.empty()) {
            continue;
        }
        Vec3 seat;
        try {
            seat = datumAt(w, h.seat, memberTravels(w, {})).direction;
        } catch (const Error&) {
            continue; // a missing seat is reported by validate()
        }
        if (seat.norm() < kTol) {
            continue;
        }
        seat.normalize();
        const double degrees =
            std::acos(std::clamp(seat.dot(up), -1.0, 1.0)) * 180.0 / std::numbers::pi;
        if (degrees > toleranceDegrees) {
            return UpMismatch{h.name, h.seat, seat, degrees};
        }
    }
    return std::nullopt;
}

std::string writeWorkholdingArchive(const WorkholdingPackage& package) {
    ZipWriter w;
    if (!mz_zip_writer_init_heap(&w.zip, 0, 64 * 1024)) {
        throw Error(ErrorCode::Internal, "cannot initialize zip writer");
    }
    auto add = [&](const std::string& name, const std::string& data) {
        if (!mz_zip_writer_add_mem(&w.zip, name.c_str(), data.data(), data.size(),
                                   MZ_DEFAULT_LEVEL)) {
            throw Error(ErrorCode::Internal, "cannot add zip entry " + name);
        }
    };
    add("workholding.json", dumpJson(toJson(package.workholding)));
    std::set<std::string> written;
    for (const WorkholdingPart& p : package.workholding.parts) {
        const auto it = package.files.find(p.sha256);
        if (it == package.files.end()) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the file of part '{}' is missing", p.name));
        }
        if (written.insert(p.sha256).second) {
            add("bodies/" + p.sha256 + ".step", it->second);
        }
    }
    void* buffer = nullptr;
    size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&w.zip, &buffer, &size)) {
        throw Error(ErrorCode::Internal, "cannot finalize zip archive");
    }
    std::unique_ptr<void, decltype(&mz_free)> owned(buffer, &mz_free);
    return {static_cast<const char*>(buffer), size};
}

WorkholdingPackage readWorkholdingArchive(std::string_view bytes, std::string_view sourceName) {
    ZipReader r;
    if (!mz_zip_reader_init_mem(&r.zip, bytes.data(), bytes.size(), 0)) {
        throw Error(ErrorCode::Parse, fmt::format("{}: not a workholding file", sourceName));
    }
    static const std::regex bodyName("^bodies/([0-9a-f]{64})\\.step$");
    std::string json;
    std::map<std::string, std::string> files;
    const mz_uint count = mz_zip_reader_get_num_files(&r.zip);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&r.zip, i, &stat) || stat.m_is_directory) {
            continue;
        }
        const std::string name = stat.m_filename;
        std::smatch m;
        const bool isJson = name == "workholding.json";
        const bool isBody = std::regex_match(name, m, bodyName);
        if (!isJson && !isBody) {
            continue;
        }
        if (stat.m_uncomp_size > kMaxEntryBytes) {
            throw Error(ErrorCode::Parse,
                        fmt::format("{}: entry {} is too large", sourceName, name));
        }
        size_t size = 0;
        void* data = mz_zip_reader_extract_to_heap(&r.zip, i, &size, 0);
        if (!data) {
            throw Error(ErrorCode::Parse, fmt::format("{}: cannot extract {}", sourceName, name));
        }
        std::unique_ptr<void, decltype(&mz_free)> owned(data, &mz_free);
        std::string content(static_cast<const char*>(data), size);
        if (isJson) {
            json = std::move(content);
        } else {
            const std::string sha = m[1].str();
            if (sha256Hex(content) != sha) {
                throw Error(
                    ErrorCode::Parse,
                    fmt::format("{}: part file {} is corrupt (hash mismatch)", sourceName, name));
            }
            files.emplace(sha, std::move(content));
        }
    }
    if (json.empty()) {
        throw Error(ErrorCode::Parse, fmt::format("{}: no workholding.json", sourceName));
    }
    WorkholdingPackage out;
    out.workholding = workholdingFromJson(
        parseJson(json, fmt::format("{}/workholding.json", sourceName)), sourceName);
    straightenJawTravel(out.workholding);
    for (const WorkholdingPart& p : out.workholding.parts) {
        const auto it = files.find(p.sha256);
        if (it == files.end()) {
            throw Error(ErrorCode::Parse,
                        fmt::format("{}: the file of part '{}' is missing", sourceName, p.name));
        }
        out.files.emplace(p.sha256, it->second);
    }
    return out;
}

void saveWorkholdingFile(const std::filesystem::path& path, const WorkholdingPackage& package) {
    writeFileAtomic(path, writeWorkholdingArchive(package));
}

WorkholdingPackage loadWorkholdingFile(const std::filesystem::path& path) {
    const std::u8string u8 = path.filename().u8string();
    return readWorkholdingArchive(readFileBytes(path), std::string(u8.begin(), u8.end()));
}

std::map<std::string, double> memberTravels(const WorkholdingTemplate& w,
                                            const std::map<std::string, double>& own) {
    std::map<std::string, double> out;
    for (const WorkholdingMember& m : w.members) {
        if (m.linkedTo.empty()) {
            const auto it = own.find(m.name);
            out[m.name] = it == own.end() ? 0.0 : it->second;
        }
    }
    for (const WorkholdingMember& m : w.members) {
        if (!m.linkedTo.empty()) {
            const auto it = out.find(m.linkedTo);
            out[m.name] = m.ratio * (it == out.end() ? 0.0 : it->second);
        }
    }
    return out;
}

DatumValue datumAt(const WorkholdingTemplate& w, std::string_view name,
                   const std::map<std::string, double>& travel) {
    return datumValue(w, name, travel, 0);
}

double holdingOpening(const WorkholdingTemplate& w, const StockHolding& holding,
                      const std::map<std::string, double>& travel) {
    return openingWith(w, holding, holdingAxis(w, holding, travel), travel);
}

namespace {

/// A dovetail's centre across it, along its X axis `aT` (DL-0127): its centre datum's axis, else
/// on a rotary mount its mount axis (the mount datum, else the template origin, along up). Nullopt
/// when it has none.
std::optional<double> centreAcross(const WorkholdingTemplate& w, const StockHolding& h,
                                   const Vec3& aT, const std::map<std::string, double>& travel,
                                   bool rotaryMount) {
    if (!h.centre.empty()) {
        // The fixture's centre stays where it is: one carried by a member would move as the
        // flanks close, and the stock placed on it before would end up off it.
        if (const std::string member = movingMemberOf(w, h.centre); !member.empty()) {
            throw userError(fmt::format("the centre '{}' of '{}' moves with '{}': pick a centre "
                                        "on the fixture's body",
                                        h.centre, w.name, member));
        }
        return datumAt(w, h.centre, travel).point.dot(aT);
    }
    if (rotaryMount) {
        return (w.mount.empty() ? Vec3(Vec3::Zero()) : datumAt(w, w.mount, travel).point).dot(aT);
    }
    return std::nullopt;
}

const std::string& fixedFlankDatum(const StockHolding& h) {
    return h.fixedFlank == FixedFlank::FlankA ? h.faceA : h.faceB;
}

/// The tenon's middle across a dovetail (along `aT`) with the members at `travel`, closed on a
/// tenon `width` wide: midway between the flanks, or half the width from the fixed flank.
double tenonMiddle(const WorkholdingTemplate& w, const StockHolding& h, const Vec3& aT,
                   double width, const std::map<std::string, double>& travel) {
    if (h.fixedFlank == FixedFlank::None) {
        return 0.5 * (flankAt(w, h, aT, h.faceA, travel) + flankAt(w, h, aT, h.faceB, travel));
    }
    const double fixed = flankAt(w, h, aT, fixedFlankDatum(h), travel);
    return h.fixedFlank == FixedFlank::FlankA ? fixed + 0.5 * width : fixed - 0.5 * width;
}

/// The members' travel with a dovetail closed on a tenon `width` wide. Self-centring: the member
/// that moves flank B closes it (travelsForOpening, which refuses another width when none does).
/// With a fixed flank, the member that moves the other flank closes it and the fixed flank stays
/// where it is; refused when closing moves the fixed flank. No member moving the flanks: they stay
/// as modelled (the other flank only has to open to the tenon).
std::map<std::string, double> closedOnTenon(const WorkholdingTemplate& w, const StockHolding& h,
                                            double width,
                                            const std::map<std::string, double>& own) {
    if (h.fixedFlank == FixedFlank::None) {
        return travelsForOpening(w, h, width, own);
    }
    if (!openingRange(w, h, own)) {
        return memberTravels(w, own);
    }
    const std::map<std::string, double> start = memberTravels(w, own);
    const Vec3 aT = holdingAxis(w, h, start);
    const std::string& fixed = fixedFlankDatum(h);
    // Closed by the other flank's member (drivingFace), as openingRange reports its range.
    std::map<std::string, double> closed = travelsForOpening(w, h, width, own);
    const double moved = flankAt(w, h, aT, fixed, closed) - flankAt(w, h, aT, fixed, start);
    if (std::abs(moved) > kTol) {
        throw userError(fmt::format("the fixed flank '{}' of '{}' moves {:.3f} mm when the "
                                    "dovetail closes: make the flank that stays the fixed flank, "
                                    "or Self-centring",
                                    fixed, w.name, std::abs(moved)));
    }
    return closed;
}

} // namespace

double dovetailWidth(const WorkholdingTemplate& w, const StockHolding& holding,
                     const std::map<std::string, double>& own, bool rotaryMount) {
    const std::map<std::string, double> travel = memberTravels(w, own);
    const Vec3 aT = holdingAxis(w, holding, travel);
    if (holding.fixedFlank != FixedFlank::None) {
        if (const auto centre = centreAcross(w, holding, aT, travel, rotaryMount)) {
            const std::string& flank = fixedFlankDatum(holding);
            const double at = flankAt(w, holding, aT, flank, travel);
            const double half =
                holding.fixedFlank == FixedFlank::FlankA ? *centre - at : at - *centre;
            if (!(half > kTol)) {
                throw userError(fmt::format("the centre of the dovetail '{}' of '{}' is not "
                                            "between its flanks: it is {:.3f} mm outside the "
                                            "fixed flank '{}'",
                                            holding.name, w.name, -half, flank));
            }
            return 2.0 * half;
        }
    }
    return openingWith(w, holding, aT, travel);
}

std::optional<double> dovetailOffCentre(const WorkholdingTemplate& w, const StockHolding& holding,
                                        std::optional<double> width,
                                        const std::map<std::string, double>& own,
                                        bool rotaryMount) {
    const std::map<std::string, double> travel = memberTravels(w, own);
    const Vec3 aT = holdingAxis(w, holding, travel);
    if (!centreAcross(w, holding, aT, travel, rotaryMount)) {
        return std::nullopt;
    }
    const double held = width                      ? *width
                        : holding.tenonWidth > 0.0 ? holding.tenonWidth
                                                   : dovetailWidth(w, holding, own, rotaryMount);
    const std::map<std::string, double> closed = closedOnTenon(w, holding, held, own);
    return std::abs(tenonMiddle(w, holding, aT, held, closed) -
                    *centreAcross(w, holding, aT, closed, rotaryMount));
}

double DovetailTenon::bottomWidth() const {
    return width + depth * (1.0 / std::tan(angleA) + 1.0 / std::tan(angleB));
}

DovetailTenon dovetailTenon(const WorkholdingTemplate& w, const StockHolding& holding,
                            std::optional<double> width, const std::map<std::string, double>& own,
                            bool rotaryMount) {
    if (holding.kind != HoldingKind::Dovetail) {
        throw userError(
            fmt::format("the holding '{}' of '{}' is not a dovetail", holding.name, w.name));
    }
    const std::map<std::string, double> travel = memberTravels(w, own);
    const Vec3 up = upOf(w);
    const Vec3 aT = holdingAxis(w, holding, travel);
    // A member moves its flank along a line, so the flank's direction is the modelled one at
    // any opening.
    const auto angle = [&](const std::string& flank) {
        const Vec3 n = datumAt(w, flank, travel).direction;
        const double across = std::abs(aT.dot(n));
        const double down = -up.dot(n);
        if (across < kTol) {
            throw userError(fmt::format("the flank '{}' of '{}' runs across the dovetail: pick a "
                                        "flank face",
                                        flank, w.name));
        }
        if (down < -kTol) {
            throw userError(fmt::format("the flank '{}' of '{}' leans away from the tenon: it "
                                        "would not hold the stock down",
                                        flank, w.name));
        }
        return std::atan2(across, std::max(down, 0.0));
    };
    DovetailTenon t;
    t.angleA = angle(holding.faceA);
    t.angleB = angle(holding.faceB);
    t.width = width                      ? *width
              : holding.tenonWidth > 0.0 ? holding.tenonWidth
                                         : dovetailWidth(w, holding, own, rotaryMount);
    t.depth = holding.tenonDepth();
    if (!(t.depth > 0.0)) {
        throw userError(
            holding.floorDepth > 0.0
                ? fmt::format("the dovetail '{}' of '{}' leaves no tenon: its floor is {:.3f} mm "
                              "below the seat and the floor clearance is {:.3f} mm",
                              holding.name, w.name, holding.floorDepth, holding.floorClearance)
                : fmt::format("the dovetail '{}' of '{}' has no tenon depth: type one, or pick "
                              "its flanks on the model so the floor is found",
                              holding.name, w.name));
    }
    if (holding.floorDepth > 0.0 && t.depth > holding.floorDepth - holding.floorClearance + kTol) {
        throw userError(fmt::format(
            "the tenon of the dovetail '{}' of '{}' is {:.3f} mm deep: with the floor {:.3f} mm "
            "below the seat it leaves less than the floor clearance of {:.3f} mm",
            holding.name, w.name, t.depth, holding.floorDepth, holding.floorClearance));
    }
    t.slotWidth = holding.slotWidth;
    t.slotOffsets = holding.slotOffsets;
    t.slotAcross = holding.slotAcross;
    // The pins stay where they are and the stock is centred between the flanks as this width
    // closes them, or half the width from the fixed flank (poseWorkholding). The holding keeps
    // each pin across the dovetail from the middle between the flanks as modelled
    // (dovetailPins): where one flank stays and the other moves, or a fixed flank locates a
    // tenon of another width, the tenon's middle is elsewhere, and the slots with it.
    if (!t.slotOffsets.empty() && (!w.members.empty() || holding.fixedFlank != FixedFlank::None)) {
        const std::map<std::string, double> modelled = memberTravels(w, {});
        const double moved =
            tenonMiddle(w, holding, aT, t.width, closedOnTenon(w, holding, t.width, own)) -
            0.5 * (flankAt(w, holding, aT, holding.faceA, modelled) +
                   flankAt(w, holding, aT, holding.faceB, modelled));
        if (std::abs(moved) > 1e-12) {
            // No positions across: every pin on the middle as modelled (the file leaves them
            // out), which is no longer the tenon's middle.
            t.slotAcross.resize(t.slotOffsets.size(), 0.0);
            for (double& across : t.slotAcross) {
                across -= moved;
            }
        }
    }
    return t;
}

DovetailPins dovetailPins(const WorkholdingTemplate& w, const StockHolding& holding,
                          const std::vector<WorkholdingPick>& picks, const PartModelFn& modelOf) {
    if (holding.kind != HoldingKind::Dovetail) {
        throw userError(
            fmt::format("the holding '{}' of '{}' is not a dovetail", holding.name, w.name));
    }
    const std::map<std::string, double> travel = memberTravels(w, {});
    const Vec3 up = upOf(w);
    const Vec3 aT = holdingAxis(w, holding, travel);
    const Vec3 bT = up.cross(aT);
    // The stock's middle, as the pose has it: midway between the flanks at the seat, level
    // with flank A's middle along the dovetail.
    const double centre = 0.5 * (flankAt(w, holding, aT, holding.faceA, travel) +
                                 flankAt(w, holding, aT, holding.faceB, travel));
    const double middle = datumAt(w, holding.faceA, travel).point.dot(bT);
    const double seat = datumAt(w, holding.seat, travel).point.dot(up);
    DovetailPins out;
    std::vector<double> tops; // per pin, the highest of what is picked of it
    for (const WorkholdingPick& pick : picks) {
        const WorkholdingPart* part = w.findPart(pick.part);
        const cad::Model* model = part ? modelOf(*part) : nullptr;
        if (!model || model->isNull()) {
            throw userError(fmt::format("a locating pin's part of '{}' is not loaded", w.name));
        }
        const char* what = "a locating pin is picked by its round side: a cylinder sticking up "
                           "from the fixture's floor";
        if (pick.type != cad::SubShapeType::Face) {
            throw userError(what);
        }
        const cad::SubShapeGeometry g = cad::subShapeGeometry(*model, pick.type, pick.index);
        if (g.kind != cad::SubShapeGeometry::Kind::Cylinder ||
            std::abs(g.direction.dot(up)) < 1.0 - 1e-6) {
            throw userError(what);
        }
        const double along = g.point.dot(bT) - middle;
        const double across = g.point.dot(aT) - centre;
        double top = std::max(g.axisStart.dot(up), g.axisEnd.dot(up));
        // The whole pin: a stepped one has a round face per step, and any of them may be the
        // one picked. Its top is the highest of the round faces on the picked one's axis.
        for (int f = 1; f <= cad::subShapeCount(*model, cad::SubShapeType::Face); ++f) {
            if (f == pick.index) {
                continue;
            }
            const cad::SubShapeGeometry o =
                cad::subShapeGeometry(*model, cad::SubShapeType::Face, f);
            if (o.kind != cad::SubShapeGeometry::Kind::Cylinder ||
                std::abs(o.direction.dot(up)) < 1.0 - 1e-6) {
                continue;
            }
            const Vec3 apart = o.point - g.point;
            if ((apart - apart.dot(up) * up).norm() < 1e-6) {
                top = std::max({top, o.axisStart.dot(up), o.axisEnd.dot(up)});
            }
        }
        out.diameter = std::max(out.diameter, 2.0 * g.radius);
        bool known = false;
        for (std::size_t i = 0; i < out.along.size(); ++i) {
            if (std::abs(out.along[i] - along) < 1e-6 && std::abs(out.across[i] - across) < 1e-6) {
                known = true;
                tops[i] = std::max(tops[i], top);
            }
        }
        if (!known) {
            out.along.push_back(along);
            out.across.push_back(across);
            tops.push_back(top);
        }
    }
    if (!tops.empty()) {
        out.top = seat - *std::max_element(tops.begin(), tops.end());
        out.lowest = seat - *std::min_element(tops.begin(), tops.end());
    }
    return out;
}

void setDovetailSlots(StockHolding& holding, const DovetailPins& pins, double width) {
    holding.slotOffsets = pins.along;
    holding.slotAcross = pins.across;
    if (pins.along.empty()) {
        return;
    }
    // A slot is as deep as the tenon, so a pin stays below the seat (the stock's shoulder).
    if (pins.top < -kTol) {
        throw userError(fmt::format("a locating pin sticks up {:.3f} mm above the seat: a slot is "
                                    "as deep as the tenon, so the stock would not sit over it",
                                    -pins.top));
    }
    // And every pin reaches into its slot, which starts at the tenon's bottom: the lowest too.
    const double depth = holding.tenonDepth();
    const double lowest = std::max(pins.top, pins.lowest);
    if (depth > 0.0 && lowest > depth - kTol) {
        throw userError(fmt::format("a locating pin's top is {:.3f} mm below the seat and the "
                                    "tenon is {:.3f} mm deep: the pin does not reach its slot",
                                    lowest, depth));
    }
    // A width typed is one the pins fit: the slots are all the holding keeps of them.
    if (width > 0.0 && width < pins.diameter - kTol) {
        throw userError(fmt::format("the slot width {:.3f} mm is less than the locating pin's "
                                    "diameter of {:.3f} mm: type a wider one, or 0 for the "
                                    "pin's diameter",
                                    width, pins.diameter));
    }
    holding.slotWidth = width > 0.0 ? width : pins.diameter;
}

std::optional<double> dovetailFloorDepth(const WorkholdingTemplate& w, const StockHolding& holding,
                                         const PartModelFn& modelOf) {
    if (holding.kind != HoldingKind::Dovetail) {
        return std::nullopt;
    }
    const Vec3 up = upOf(w);
    const WorkholdingDatum* seat = w.findDatum(holding.seat);
    if (!seat) {
        return std::nullopt;
    }
    // The flank that ends higher: the tenon must clear the floor under both.
    double floor = -std::numeric_limits<double>::infinity();
    for (const std::string& name : {holding.faceA, holding.faceB}) {
        const WorkholdingDatum* d = w.findDatum(name);
        const WorkholdingPart* part =
            d && d->kind == DatumKind::Picked && d->part && d->type == cad::SubShapeType::Face
                ? w.findPart(*d->part)
                : nullptr;
        const cad::Model* model = part ? modelOf(*part) : nullptr;
        if (!model || model->isNull()) {
            return std::nullopt;
        }
        try {
            floor = std::max(floor, cad::subShapeExtent(*model, d->type, d->index, up).first);
        } catch (const Error&) {
            return std::nullopt;
        }
    }
    try {
        const double depth = datumAt(w, holding.seat, memberTravels(w, {})).point.dot(up) - floor;
        return depth > kTol ? depth : 0.0;
    } catch (const Error&) {
        return std::nullopt;
    }
}

std::map<std::string, double> travelsForOpening(const WorkholdingTemplate& w,
                                                const StockHolding& holding, double opening,
                                                const std::map<std::string, double>& own) {
    const Vec3 aT = holdingAxis(w, holding, memberTravels(w, own));
    return closeOn(
        w, own, opening, datumMember(w, drivingFace(holding)),
        [&](const std::map<std::string, double>& t) { return openingWith(w, holding, aT, t); },
        holding.kind == HoldingKind::Dovetail ? "the flanks" : "the jaws");
}

namespace {

/// The driving member of a holding's opening, the travel range it can use (its own and its
/// followers', each within its range) and the opening with every member at `own`.
struct OpeningDrive {
    Driver driver;
    double start = 0.0; ///< The driver's travel in `own`.
    double now = 0.0;   ///< The opening at `own`.
    double lo = 0.0;    ///< The driver's usable travel.
    double hi = 0.0;
};
std::optional<OpeningDrive> openingDrive(const WorkholdingTemplate& w, const StockHolding& h,
                                         const std::map<std::string, double>& own, const Vec3& aT) {
    const OpeningFn opening = [&](const std::map<std::string, double>& t) {
        return openingWith(w, h, aT, t);
    };
    const auto d = driverOf(w, own, datumMember(w, drivingFace(h)), opening);
    if (!d) {
        return std::nullopt;
    }
    const WorkholdingMember* m = w.findMember(d->member);
    OpeningDrive out{*d, own.contains(d->member) ? own.at(d->member) : 0.0,
                     opening(memberTravels(w, own)), m->minTravel, m->maxTravel};
    for (const WorkholdingMember& f : w.members) {
        if (f.linkedTo == d->member && std::abs(f.ratio) > 1e-12) {
            const double a = f.minTravel / f.ratio;
            const double b = f.maxTravel / f.ratio;
            out.lo = std::max(out.lo, std::min(a, b));
            out.hi = std::min(out.hi, std::max(a, b));
        }
    }
    return out;
}

/// The openings a holding's drive reaches, measured along `aT`.
std::optional<std::pair<double, double>> openingRangeAlong(const WorkholdingTemplate& w,
                                                           const StockHolding& holding,
                                                           const std::map<std::string, double>& own,
                                                           const Vec3& aT) {
    const auto d = openingDrive(w, holding, own, aT);
    if (!d || d->hi < d->lo) {
        return std::nullopt;
    }
    const double a = d->now + (d->lo - d->start) * d->driver.slope;
    const double b = d->now + (d->hi - d->start) * d->driver.slope;
    return std::pair{std::min(a, b), std::max(a, b)};
}

/// The line between the middles of a jaw or dovetail holding's faces as modelled, square to up,
/// where it is not square to face A: the faces are not opposite each other.
struct SlantedFaces {
    Vec3 line = Vec3::UnitX();
    Vec3 square = Vec3::UnitX();
};
std::optional<SlantedFaces> slantedFaces(const WorkholdingTemplate& w, const StockHolding& h) {
    if (h.kind != HoldingKind::Jaws && h.kind != HoldingKind::Dovetail) {
        return std::nullopt;
    }
    const Vec3 up = upOf(w);
    const DatumValue a = datumAt(w, h.faceA, {});
    Vec3 line = datumAt(w, h.faceB, {}).point - a.point;
    line -= line.dot(up) * up;
    if (line.norm() < kTol) {
        return std::nullopt;
    }
    const Vec3 square = squareAcross(a.direction, shapeOf(w, h.faceA), line, up);
    line.normalize();
    if ((square - line).norm() < kTol) {
        return std::nullopt;
    }
    return SlantedFaces{line, square};
}

} // namespace

std::optional<std::pair<double, double>> openingRange(const WorkholdingTemplate& w,
                                                      const StockHolding& holding,
                                                      const std::map<std::string, double>& own) {
    return openingRangeAlong(w, holding, own, holdingAxis(w, holding, memberTravels(w, own)));
}

bool jawsHeldOffSquare(const WorkholdingTemplate& w) {
    return std::any_of(w.holdings.begin(), w.holdings.end(), [&](const StockHolding& h) {
        if (h.kind != HoldingKind::Jaws) {
            return false;
        }
        try {
            if (slantedFaces(w, h)) {
                return true;
            }
            // Opposite as modelled, but a jaw that travels at an angle leaves the other's middle.
            const Vec3 up = upOf(w);
            const Vec3 across = holdingAxis(w, h, memberTravels(w, {}));
            const std::set<std::string> moving = faceMembers(w, h);
            return std::any_of(moving.begin(), moving.end(), [&](const std::string& name) {
                const WorkholdingMember* m = w.findMember(name);
                const Vec3 along = m->direction - m->direction.dot(up) * up;
                return along.cross(across).norm() > kTol;
            });
        } catch (const Error&) {
            return false; // Its datums are broken: validate() names them.
        }
    });
}

void straightenJawTravel(WorkholdingTemplate& w) {
    // The file keeps the directions to 10 digits at the least (the library's table).
    constexpr double kSame = 1e-8;
    // Finer than what tells a slanted line from a square one: once straight, always straight.
    constexpr double kAgree = 0.5 * kTol;
    // What each jaw pair asks of the members that move it, all from the values in the file: a
    // member may move several pairs, and reading a file again must change nothing more.
    std::map<std::string, std::vector<Vec3>> across; // the straight ways of its pairs
    std::map<std::string, Vec3> straight;            // where a pair has it on the wizard's line
    std::vector<std::pair<const StockHolding*, SlantedFaces>> slanted;
    for (const StockHolding& h : w.holdings) {
        if (h.kind != HoldingKind::Jaws && h.kind != HoldingKind::Dovetail) {
            continue;
        }
        try {
            const auto faces = slantedFaces(w, h);
            const Vec3 square = faces ? faces->square : holdingAxis(w, h, {});
            if (faces) {
                slanted.emplace_back(&h, *faces);
            }
            for (const std::string& name : faceMembers(w, h)) {
                across[name].push_back(square);
                const Vec3 stored = w.findMember(name)->direction;
                // The wizard's directions, both ways along the line. Any other was typed.
                if (faces && (stored - faces->line).norm() < kSame) {
                    straight.emplace(name, square);
                } else if (faces && (stored + faces->line).norm() < kSame) {
                    straight.emplace(name, Vec3(-square));
                }
            }
        } catch (const Error&) {
            // Its datums are broken: validate() names them.
        }
    }
    // Pairs that do not agree on a member's straight way leave it as it is.
    std::erase_if(straight, [&](const auto& member) {
        const std::vector<Vec3>& ways = across.at(member.first);
        return std::any_of(ways.begin(), ways.end(), [&](const Vec3& way) {
            return std::min((way - member.second).norm(), (way + member.second).norm()) > kAgree;
        });
    });
    if (straight.empty()) {
        return;
    }
    WorkholdingTemplate fixed = w;
    for (WorkholdingMember& m : fixed.members) {
        if (const auto it = straight.find(m.name); it != straight.end()) {
            m.direction = it->second;
        }
    }
    // The openings the vise was set up with stay (the first pair's, where a member moves several);
    // a jaw holding's were measured along the line.
    std::set<std::string> ranged;
    for (const auto& [h, faces] : slanted) {
        try {
            const std::set<std::string> moving = faceMembers(w, *h);
            const Vec3 along = h->kind == HoldingKind::Jaws ? faces.line : faces.square;
            const auto drive = openingDrive(w, *h, {}, along);
            const auto range = openingRangeAlong(w, *h, {}, along);
            if (drive && range &&
                std::any_of(moving.begin(), moving.end(),
                            [&](const std::string& name) { return straight.contains(name); }) &&
                ranged.insert(drive->driver.member).second) {
                setOpeningRange(fixed, *h, range->first, range->second);
            }
        } catch (const Error&) {
            // Nothing opens it: no range to keep.
        }
    }
    w.members = std::move(fixed.members);
}

void setOpeningRange(WorkholdingTemplate& w, const StockHolding& holding, double smallest,
                     double largest) {
    const auto d = openingDrive(w, holding, {}, holdingAxis(w, holding, memberTravels(w, {})));
    if (!d) {
        throw userError(fmt::format("no member of '{}' moves the faces of '{}': put the moving "
                                    "jaw's face on a moving part",
                                    w.name, holding.name));
    }
    const double t0 = (smallest - d->now) / d->driver.slope;
    const double t1 = (largest - d->now) / d->driver.slope;
    for (WorkholdingMember& m : w.members) {
        const double r = m.name == d->driver.member       ? 1.0
                         : m.linkedTo == d->driver.member ? m.ratio
                                                          : 0.0;
        if (r != 0.0) {
            m.minTravel = std::min(r * t0, r * t1);
            m.maxTravel = std::max(r * t0, r * t1);
        }
    }
}

std::vector<std::string> missingAnswers(const WorkholdingAnswers& a) {
    std::vector<std::string> out;
    const bool centring = a.type == FixtureType::SelfCentringVise;
    switch (a.type) {
    case FixtureType::Vise:
    case FixtureType::SelfCentringVise:
        if (centring && a.opposite.empty()) {
            out.emplace_back("click the parts of the first jaw");
        }
        if (a.moving.empty()) {
            out.emplace_back(centring ? "click the parts of the second jaw"
                                      : "click the parts of the moving jaw");
        }
        if (!a.faceA) {
            out.emplace_back(centring ? "click the first jaw's clamping face"
                                      : "click the fixed jaw's clamping face");
        }
        if (!a.faceB) {
            out.emplace_back(centring ? "click the second jaw's clamping face"
                                      : "click the moving jaw's clamping face");
        }
        if (!a.top) {
            out.emplace_back("click the top of the jaws");
        }
        break;
    case FixtureType::Dovetail:
        if (!a.faceA) {
            out.emplace_back("click the fixed flank");
        }
        if (!a.faceB) {
            out.emplace_back("click the other flank");
        }
        if (!a.top) {
            out.emplace_back("click the seat the stock's shoulder sits on");
        }
        break;
    case FixtureType::Seat:
        if (!a.top) {
            out.emplace_back("click the face the stock sits on");
        }
        break;
    case FixtureType::Custom:
        out.emplace_back("choose what kind of workholding it is");
        break;
    case FixtureType::Chuck:
    case FixtureType::Collet:
        if (a.type == FixtureType::Chuck && a.moving.empty()) {
            out.emplace_back("click the parts of every jaw");
        }
        if (!a.axis) {
            out.emplace_back("click a round face on the chuck's axis");
        }
        if (!a.faceA) {
            out.emplace_back(a.type == FixtureType::Chuck ? "click a jaw's gripping face"
                                                          : "click the collet's bore");
        }
        if (!a.top) {
            out.emplace_back(
                a.type == FixtureType::Chuck
                    ? "click the front of the jaws (or the step the stock sits against)"
                    : "click the front of the collet");
        }
        if (a.gripDepth < 0.0) {
            out.emplace_back("the grip length must not be negative");
        }
        break;
    }
    if (a.type != FixtureType::Seat && !(a.type == FixtureType::Dovetail && a.moving.empty()) &&
        !(a.maxOpening > a.minOpening)) {
        out.emplace_back(a.type == FixtureType::Chuck || a.type == FixtureType::Collet
                             ? "the largest diameter gripped must be larger than the smallest"
                             : "the largest opening must be larger than the smallest");
    }
    return out;
}

namespace {

/// A chuck or collet from the wizard's answers (buildWorkholding): its jaws grouped by their
/// angle about the axis, each a member moving radially, all linked to the one with the gripping
/// face; datums on the axis, the gripping face (a point on it at the radius gripped) and the
/// front; the chuck holding.
template <typename PickFn>
void buildChuck(WorkholdingTemplate& w, const WorkholdingAnswers& a,
                std::vector<WorkholdingPart>& parts, const PickFn& pick,
                const PartModelFn& modelOf) {
    const bool collet = a.type == FixtureType::Collet;
    auto partOf = [&](const Uuid& id) -> WorkholdingPart& {
        for (WorkholdingPart& p : parts) {
            if (p.id == id) {
                return p;
            }
        }
        throw userError("a part picked for the workholding is not among its parts");
    };
    const WorkholdingDatum axis = pick(*a.axis, collet ? "Collet axis" : "Chuck axis");
    const WorkholdingDatum front = pick(*a.top, collet ? "Collet front" : "Jaw front");
    if (axis.direction.norm() < kTol) {
        throw userError("the chuck's axis needs a round face (or the chuck's flat face)");
    }
    Vec3 d = axis.direction.normalized();
    if (front.direction.dot(d) < 0.0) {
        d = -d;
    }
    if (std::abs(front.direction.dot(d)) < 0.9) {
        throw userError(collet ? "the front of the collet must face along its axis"
                               : "the front of the jaws must face along the chuck's axis");
    }
    w.up = d;
    auto radial = [&](const Vec3& p) {
        const Vec3 r = p - axis.point;
        return Vec3(r - r.dot(d) * d);
    };
    // The gripping face: a point on it at the radius gripped (a round face's datum is its axis).
    WorkholdingPick grip = *a.faceA;
    if (!grip.onFace && grip.type == cad::SubShapeType::Face) {
        if (const cad::Model* m = modelOf(partOf(grip.part))) {
            const cad::SubShapeGeometry g = cad::subShapeGeometry(*m, grip.type, grip.index);
            if (g.kind == cad::SubShapeGeometry::Kind::Cylinder) {
                const Vec3 c = cad::signatureOf(*m, grip.type, grip.index).centroid;
                const Vec3 gd = g.direction.normalized();
                Vec3 out = c - g.point;
                out -= out.dot(gd) * gd;
                if (out.norm() < kTol) {
                    out = gd.unitOrthogonal(); // a full bore: any side
                }
                grip.onFace = g.point + (c - g.point).dot(gd) * gd + g.radius * out.normalized();
            }
        }
    }
    const WorkholdingDatum face = pick(grip, "Gripping face");
    if (radial(face.point).norm() < kTol) {
        throw userError(collet ? "the collet's bore is on its axis: pick the bore's face"
                               : "the gripping face is on the chuck's axis: pick a jaw's face");
    }
    if (!collet) {
        // Jaws: parts at the same angle about the axis move together.
        const Vec3 e1 = d.unitOrthogonal();
        const Vec3 e2 = d.cross(e1);
        struct Jaw {
            double angle = 0.0;
            Vec3 direction = Vec3::Zero();
            std::vector<Uuid> parts;
        };
        std::vector<Jaw> jaws;
        for (const Uuid& id : a.moving) {
            const WorkholdingPart& part = partOf(id);
            const cad::Model* m = modelOf(part);
            if (!m) {
                throw userError(fmt::format("the part '{}' is not loaded", part.name));
            }
            const Vec3 r = radial(m->info().bounds.center());
            if (r.norm() < kTol) {
                throw userError(fmt::format("the part '{}' sits on the chuck's axis: it cannot be "
                                            "a jaw",
                                            part.name));
            }
            const double angle = std::atan2(r.dot(e2), r.dot(e1));
            auto same = std::find_if(jaws.begin(), jaws.end(), [&](const Jaw& j) {
                return std::abs(std::remainder(j.angle - angle, 2.0 * kPi)) < degToRad(10.0);
            });
            if (same == jaws.end()) {
                jaws.push_back({angle, r.normalized(), {id}});
            } else {
                same->parts.push_back(id);
            }
        }
        if (jaws.size() < 2) {
            throw userError("click the parts of every jaw: they all sit at one angle about the "
                            "axis");
        }
        // The jaw with the gripping face drives; the others follow it.
        const auto driver = std::find_if(jaws.begin(), jaws.end(), [&](const Jaw& j) {
            return std::find(j.parts.begin(), j.parts.end(), grip.part) != j.parts.end();
        });
        if (driver == jaws.end()) {
            throw userError("the gripping face must be on one of the jaws");
        }
        std::rotate(jaws.begin(), driver, driver + 1);
        for (std::size_t i = 0; i < jaws.size(); ++i) {
            const std::string name = fmt::format("Jaw {}", i + 1);
            w.members.push_back({name, jaws[i].direction, 0.0, 1.0, i == 0 ? "" : "Jaw 1", 1.0});
            for (const Uuid& id : jaws[i].parts) {
                partOf(id).member = name;
            }
        }
        w.parts = parts;
    }
    StockHolding h;
    h.name = collet ? "Collet" : "Chuck";
    h.kind = HoldingKind::Chuck;
    h.axis = axis.name;
    h.faceA = face.name;
    h.seat = front.name;
    h.gripDepth = a.gripDepth;
    if (collet) {
        h.minDiameter = std::max(0.0, a.minOpening);
        h.maxDiameter = a.maxOpening;
    }
    w.holdings.push_back(h);
    if (!w.members.empty()) {
        setOpeningRange(w, w.holdings.front(), a.minOpening, a.maxOpening);
    }
}

} // namespace

WorkholdingTemplate buildWorkholding(const WorkholdingAnswers& a,
                                     std::vector<WorkholdingPart> parts,
                                     const PartModelFn& modelOf) {
    if (const auto missing = missingAnswers(a); !missing.empty()) {
        throw userError("the workholding is not set up yet: " + missing.front());
    }
    WorkholdingTemplate w;
    w.name = a.name.empty() ? std::string("Workholding") : a.name;
    w.description = a.description;
    w.type = a.type;
    auto partIndex = [&](const Uuid& id) {
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (parts[i].id == id) {
                return i;
            }
        }
        throw userError("a part picked for the workholding is not among its parts");
    };
    const char* kMoving = "Moving jaw";
    const char* kOpposite = "Opposite jaw";
    for (WorkholdingPart& p : parts) {
        p.member.clear();
    }
    for (const Uuid& id : a.moving) {
        // A chuck's jaws get their members as they are grouped (buildChuck).
        if (a.type != FixtureType::Chuck) {
            parts[partIndex(id)].member = kMoving;
        }
    }
    for (const Uuid& id : a.opposite) {
        parts[partIndex(id)].member = kOpposite;
    }
    w.parts = parts;
    auto pick = [&](const WorkholdingPick& p, const char* name) {
        const WorkholdingPart& part = parts[partIndex(p.part)];
        const cad::Model* model = modelOf(part);
        if (!model) {
            throw userError(fmt::format("the part '{}' is not loaded", part.name));
        }
        WorkholdingDatum d = pickedDatum(name, part, *model, p.type, p.index, p.onFace);
        w.datums.push_back(d);
        return d;
    };
    const bool centring = a.type == FixtureType::SelfCentringVise;
    const bool dovetail = a.type == FixtureType::Dovetail;
    if (a.type == FixtureType::Chuck || a.type == FixtureType::Collet) {
        buildChuck(w, a, parts, pick, modelOf);
    } else if (a.type == FixtureType::Seat) {
        const WorkholdingDatum seat = pick(*a.top, "Seat");
        w.up =
            seat.direction.norm() > kTol ? Vec3(seat.direction.normalized()) : Vec3(Vec3::UnitZ());
        StockHolding h;
        h.name = "Seat";
        h.kind = HoldingKind::Seat;
        h.seat = "Seat";
        if (a.xEdge) {
            pick(*a.xEdge, "X edge");
            h.xDatum = "X edge";
        }
        h.anchor = a.anchor;
        w.holdings.push_back(h);
    } else {
        const char* nameA = dovetail   ? "Flank A"
                            : centring ? "Opposite jaw face"
                                       : "Fixed jaw face";
        const char* nameB = dovetail ? "Flank B" : "Moving jaw face";
        const WorkholdingDatum fa = pick(*a.faceA, nameA);
        const WorkholdingDatum fb = pick(*a.faceB, nameB);
        const WorkholdingDatum top = pick(*a.top, dovetail ? "Seat" : "Jaw tops");
        w.up = top.direction.norm() > kTol ? Vec3(top.direction.normalized()) : Vec3(Vec3::UnitZ());
        Vec3 across = fb.point - fa.point;
        across -= across.dot(w.up) * w.up;
        if (across.norm() < kTol) {
            throw userError("the two clamping faces have no gap between them across the jaws");
        }
        across = squareAcross(fa.direction, fa.shape, across, w.up);
        if (!a.moving.empty()) {
            w.members.push_back({kMoving, across, 0.0, 1.0, {}, 1.0});
        }
        if (centring) {
            w.members.push_back({kOpposite, Vec3(-across), 0.0, 1.0, kMoving, 1.0});
        }
        StockHolding h;
        h.name = dovetail ? "Dovetail" : "Jaws";
        h.kind = dovetail ? HoldingKind::Dovetail : HoldingKind::Jaws;
        h.faceA = nameA;
        h.faceB = nameB;
        h.seat = dovetail ? "Seat" : "Jaw tops";
        h.gripDepth = a.gripDepth;
        h.depth = a.tenonDepth;
        w.holdings.push_back(h);
        if (dovetail) {
            // The floor between the flanks, read from them: the tenon stays clear of it.
            w.holdings.back().floorDepth =
                dovetailFloorDepth(w, w.holdings.back(), modelOf).value_or(0.0);
            w.holdings.back().floorClearance = a.floorClearance;
            w.holdings.back().fixedFlank = a.fixedFlank;
            if (a.centre) {
                if (pick(*a.centre, "Centre").shape != DatumShape::Axis) {
                    throw userError("the fixture's centre is a round face: a bore, a pin or the "
                                    "mount circle");
                }
                w.holdings.back().centre = "Centre";
            }
            if (!a.pins.empty()) {
                setDovetailSlots(w.holdings.back(),
                                 dovetailPins(w, w.holdings.back(), a.pins, modelOf), a.slotWidth);
            }
        }
        if (!w.members.empty()) {
            setOpeningRange(w, w.holdings.front(), a.minOpening, a.maxOpening);
        }
    }
    if (a.mount) {
        pick(*a.mount, "Mount");
    } else {
        // The bottom centre of all the parts.
        geom3d::Aabb3 all;
        for (const WorkholdingPart& p : parts) {
            if (const cad::Model* m = modelOf(p)) {
                all.extend(m->info().bounds);
            }
        }
        WorkholdingDatum bottom;
        bottom.name = "Mount";
        bottom.kind = DatumKind::Typed;
        bottom.shape = DatumShape::Point;
        const Vec3 c = all.isEmpty() ? Vec3(Vec3::Zero()) : all.center();
        const double low = all.isEmpty() ? 0.0 : extent(all, w.up).first;
        bottom.point = c - (c.dot(w.up) - low) * w.up;
        bottom.direction = -w.up;
        w.datums.push_back(bottom);
    }
    w.mount = "Mount";
    if (const auto issues = w.validate(); !issues.empty()) {
        throw userError(issues.front());
    }
    return w;
}

std::string reachMessage(const WorkholdingReach& r, LengthUnit unit) {
    const char* suffix = unit == LengthUnit::Inch ? "in" : "mm";
    const auto length = [&](double mm) {
        return fmt::format("{:.3f}", fromMm(mm, unit));
    };
    const std::string on = r.step.empty() ? std::string() : fmt::format("on step '{}' ", r.step);
    const std::string range = fmt::format("{}\u2013{} {}", length(std::min(r.from, r.to)),
                                          length(std::max(r.from, r.to)), suffix);
    switch (r.kind) {
    case WorkholdingReach::Kind::Grip:
        return fmt::format("the jaws can't reach \u00d8{} {}: {}they grip \u00d8{}",
                           length(r.wanted), suffix, on, range);
    case WorkholdingReach::Kind::Clamp:
        return fmt::format("the jaws can't clamp \u00d8{} {} to be bored: {}they grip \u00d8{}",
                           length(r.wanted), suffix, on, range);
    case WorkholdingReach::Kind::Collet:
        return fmt::format("the collet can't hold \u00d8{} {}: it holds \u00d8{}", length(r.wanted),
                           suffix, range);
    case WorkholdingReach::Kind::Open:
        return fmt::format("the jaws can't reach {} {}: they open {}", length(r.wanted), suffix,
                           range);
    case WorkholdingReach::Kind::Tenon:
        return fmt::format("the flanks can't hold a {} {} tenon: they open {}", length(r.wanted),
                           suffix, range);
    case WorkholdingReach::Kind::Depth:
        return r.to > kTol ? fmt::format("the stock can't go {} {} in past the jaws' stop: '{}' is "
                                         "in its way {} {} in",
                                         length(r.wanted), suffix, r.by, length(r.to), suffix)
                           : fmt::format("the stock can't go {} {} in past the jaws' stop: '{}' "
                                         "is in its way there",
                                         length(r.wanted), suffix, r.by);
    }
    return {};
}

Mat3 holdingFrame(const Vec3& up) {
    const int i = modelAxisIndex(up);
    if (i < 0) {
        throw userError(fmt::format("the workholding's up ({}) must lie along a WCS axis",
                                    modelDirectionText(up)));
    }
    const Vec3 z = modelAxis(i);
    const Vec3 x = std::abs(z.x()) > 0.5 ? Vec3(Vec3::UnitY()) : Vec3(Vec3::UnitX());
    Mat3 out;
    out << x, z.cross(x), z;
    return out;
}

std::optional<Vec3> snappedWcsAxis(const Vec3& direction) {
    const UpSnap s = snapUp(direction);
    if (direction.norm() < 1e-12 || !s.snapped) {
        return std::nullopt;
    }
    return modelAxis(s.axis);
}

// -- Parallels in a vise (DL-0144) --------------------------------------------------------------

namespace {

/// How far a height or thickness may be off a parallel's for rounding [mm].
constexpr double kParallelTolerance = 1e-3;
/// More heights than this are no list to choose from.
constexpr double kMostParallels = 10000.0;

std::string parallelText(double mm, LengthUnit unit) {
    return fmt::format("{:.{}f} {}", fromMm(mm, unit), unit == LengthUnit::Inch ? 4 : 3,
                       unit == LengthUnit::Inch ? "in" : "mm");
}

/// The two parallels chosen, each flat against a jaw on the bed, middle on the first jaw's face;
/// `axes` the jaws' closing direction and up. Placed in the template's coordinates.
std::vector<PosedPart> standingParallels(const WorkholdingTemplate& w, const StockHolding& h,
                                         const SetupWorkholding& placement, const Frame& axes,
                                         const std::map<std::string, double>& travel) {
    const double height = placement.parallelHeight.value_or(0.0);
    const double thickness = placement.parallelThickness;
    if (h.bed.empty() || !(height > 0.0) || !(thickness > 0.0) || !(w.parallels.length > 0.0)) {
        return {};
    }
    const Transform3 toTemplate = axes.toParent();
    const Vec3 a = toTemplate.inverse() * datumAt(w, h.faceA, travel).point;
    const Vec3 b = toTemplate.inverse() * datumAt(w, h.faceB, travel).point;
    const double bed = (toTemplate.inverse() * datumAt(w, h.bed, travel).point).z();
    // The same two in every setup: they are of no file and in no template.
    static const Uuid ids[] = {*Uuid::parse("7a0f5c1e-55b1-4c0e-9d6a-0c9a55700001"),
                               *Uuid::parse("7a0f5c1e-55b1-4c0e-9d6a-0c9a55700002")};
    std::vector<PosedPart> out;
    for (const double x : {a.x(), b.x() - thickness}) {
        PosedPart p;
        p.id = ids[out.size()];
        p.name = fmt::format("Parallel {}", out.size() + 1);
        p.colour = 0xB9BEC6;
        p.box = Vec3(thickness, w.parallels.length, height);
        p.toWcs = toTemplate;
        p.toWcs.translate(Vec3(x, a.y() - 0.5 * w.parallels.length, bed));
        out.push_back(std::move(p));
    }
    return out;
}

} // namespace

const StockHolding* holdingUsed(const WorkholdingTemplate& w, const SetupWorkholding& placement) {
    return !placement.holding.empty() ? w.findHolding(placement.holding)
           : w.holdings.empty()       ? nullptr
                                      : &w.holdings.front();
}

bool takesParallels(const WorkholdingTemplate& w, const StockHolding& h) {
    return h.kind == HoldingKind::Jaws && w.parallels.increment > 0.0 && !h.bed.empty();
}

double bedDepth(const WorkholdingTemplate& w, const StockHolding& h) {
    const std::map<std::string, double> travel = memberTravels(w, {});
    return (datumAt(w, h.seat, travel).point - datumAt(w, h.bed, travel).point)
        .dot(w.up.normalized());
}

std::string bedProblem(const WorkholdingTemplate& w, const StockHolding& h) {
    const double depth = bedDepth(w, h);
    if (!(depth > 0.0)) {
        return "the bed must be below the jaw tops";
    }
    // The grip depth is one number: it holds only where the two keep their distance.
    const Vec3 up = w.up.normalized();
    for (const WorkholdingMember& m : w.members) {
        const std::map<std::string, double> travel = memberTravels(w, {{m.name, 100.0}});
        const double moved =
            (datumAt(w, h.seat, travel).point - datumAt(w, h.bed, travel).point).dot(up);
        if (std::abs(moved - depth) > kParallelTolerance) {
            return fmt::format("parallels need a bed and jaw tops that stay the same height apart, "
                               "and member '{}' moves one of them up or down",
                               m.name);
        }
    }
    if (depth / w.parallels.increment > kMostParallels) {
        return "the parallel increment is too small";
    }
    return {};
}

std::vector<double> parallelHeights(const WorkholdingTemplate& w, const StockHolding& h) {
    std::vector<double> out;
    if (!takesParallels(w, h)) {
        return out;
    }
    if (const std::string problem = bedProblem(w, h); !problem.empty()) {
        throw userError(fmt::format("'{}': {}", w.name, problem));
    }
    const double depth = bedDepth(w, h);
    for (int k = 1; k * w.parallels.increment < depth - kParallelTolerance; ++k) {
        out.push_back(k * w.parallels.increment);
    }
    return out;
}

double gripDepthInUse(const WorkholdingTemplate& w, const StockHolding& h,
                      const SetupWorkholding& placement) {
    if (placement.parallelHeight && takesParallels(w, h)) {
        return bedDepth(w, h) - *placement.parallelHeight;
    }
    return placement.gripDepth.value_or(h.gripDepth);
}

std::string parallelHeightProblem(const WorkholdingTemplate& w, const StockHolding& h,
                                  const SetupWorkholding& placement, LengthUnit unit) {
    if (!placement.parallelHeight) {
        return {};
    }
    const double height = *placement.parallelHeight;
    if (h.kind != HoldingKind::Jaws) {
        return height > 0.0 ? fmt::format("'{}' takes no parallels, and the setup has some {} "
                                          "high: set Parallels to None",
                                          w.name, parallelText(height, unit))
                            : std::string();
    }
    if (!takesParallels(w, h)) {
        return height > 0.0
                   ? fmt::format("'{}' takes no parallels, and the setup has some {} high: set its "
                                 "grip depth",
                                 w.name, parallelText(height, unit))
                   : fmt::format("'{}' takes no parallels, and the setup has the stock on its bed: "
                                 "set its grip depth",
                                 w.name);
    }
    if (const std::string problem = bedProblem(w, h); !problem.empty()) {
        return fmt::format("'{}': {}", w.name, problem);
    }
    if (!(height > 0.0)) {
        return {};
    }
    const std::vector<double> heights = parallelHeights(w, h);
    if (heights.empty()) {
        return fmt::format("no parallels fit under the jaw tops of '{}'", w.name);
    }
    if (height > heights.back() + kParallelTolerance) {
        return fmt::format("parallels {} high are too tall for '{}': the tallest are {}",
                           parallelText(height, unit), w.name, parallelText(heights.back(), unit));
    }
    const auto above = std::find_if(heights.begin(), heights.end(),
                                    [&](double v) { return v >= height - kParallelTolerance; });
    if (std::abs(*above - height) <= kParallelTolerance) {
        return {};
    }
    const std::string next = parallelText(*above, unit);
    return fmt::format("'{}' has no parallels {} high: the nearest {}", w.name,
                       parallelText(height, unit),
                       above == heights.begin()
                           ? fmt::format("are {}", next)
                           : fmt::format("are {} and {}", parallelText(*(above - 1), unit), next));
}

std::string parallelThicknessProblem(const WorkholdingTemplate& w, const StockHolding& h,
                                     const SetupWorkholding& placement, LengthUnit unit) {
    if (!takesParallels(w, h) || !(placement.parallelHeight.value_or(0.0) > 0.0)) {
        return {};
    }
    std::string known;
    for (const double t : w.parallels.thicknesses) {
        if (std::abs(t - placement.parallelThickness) <= kParallelTolerance) {
            return {};
        }
        known += (known.empty() ? "" : ", ") + parallelText(t, unit);
    }
    return placement.parallelThickness > 0.0
               ? fmt::format("'{}' has no parallels {} thick: it has {}", w.name,
                             parallelText(placement.parallelThickness, unit), known)
               : fmt::format("choose the parallels' thickness: '{}' has {}", w.name, known);
}

void startParallels(const Project& project, const SetupWorkholding* before,
                    SetupWorkholding& placement) {
    const WorkholdingTemplate* w = project.findWorkholding(placement.templateId);
    const StockHolding* h = w ? holdingUsed(*w, placement) : nullptr;
    const bool takes = h && takesParallels(*w, *h);
    if (before && before->templateId == placement.templateId) {
        const StockHolding* was = w ? holdingUsed(*w, *before) : nullptr;
        if (was == h || (was && takesParallels(*w, *was) == takes)) {
            return;
        }
    }
    if (placement.parallelHeight) {
        placement.gripDepth.reset(); // worked out from the other's bed
    }
    placement.parallelHeight = takes ? std::optional<double>(0.0) : std::nullopt;
    placement.parallelThickness = 0.0;
}

void settleParallels(Project& project) {
    for (Setup& s : project.setups) {
        if (!s.workholding || !s.workholding->parallelHeight) {
            continue;
        }
        const WorkholdingTemplate* w = project.findWorkholding(s.workholding->templateId);
        const StockHolding* h = w ? holdingUsed(*w, *s.workholding) : nullptr;
        if (!h || !takesParallels(*w, *h)) {
            continue; // the vise changed: its grip depth stays as it was (parallelHeightProblem)
        }
        try {
            s.workholding->gripDepth = std::max(0.0, gripDepthInUse(*w, *h, *s.workholding));
            s.formulas.erase("workholding_grip_depth");
        } catch (const Error&) {
            // The vise's datums are broken: placing it says so.
        }
    }
}

namespace {

/// poseWorkholding with the workholding's up along WCS Z: the stock's bounds and everything
/// returned in the holding frame.
WorkholdingPose poseUpright(const WorkholdingTemplate& w, const SetupWorkholding& placement,
                            const geom3d::Aabb3& stockWcs, const WorkholdingTemplate* jawSet,
                            std::optional<double> insideDiameter, bool asFarAsItGoes,
                            bool rotaryMount) {
    if (stockWcs.isEmpty()) {
        throw userError("the workholding needs the setup's stock");
    }
    if (w.holdings.empty()) {
        throw userError(fmt::format("workholding '{}' has no stock holding", w.name));
    }
    const StockHolding* holding =
        placement.holding.empty() ? &w.holdings.front() : w.findHolding(placement.holding);
    if (!holding) {
        throw userError(
            fmt::format("workholding '{}' has no holding '{}'", w.name, placement.holding));
    }
    // The stock's axes in the WCS: X turned about Z (exact for the four allowed turns).
    Vec3 aW;
    switch (placement.rotation) {
    case 0:
        aW = Vec3::UnitX();
        break;
    case 90:
        aW = Vec3::UnitY();
        break;
    case 180:
        aW = -Vec3::UnitX();
        break;
    case 270:
        aW = -Vec3::UnitY();
        break;
    default:
        throw userError("the workholding turns by 0, 90, 180 or 270 degrees");
    }
    const Vec3 bW = Vec3::UnitZ().cross(aW);
    const auto [a0, a1] = extent(stockWcs, aW);
    const auto [b0, b1] = extent(stockWcs, bW);
    const double z0 = stockWcs.min.z();
    const double z1 = stockWcs.max.z();

    WorkholdingPose out;
    out.holding = holding->name;
    out.stockWidth = a1 - a0;
    if (w.up.norm() < 1e-9) {
        throw userError(fmt::format("workholding '{}' has no up direction", w.name));
    }
    const Vec3 up = w.up.normalized();
    const std::map<std::string, double>& own = placement.travel;
    std::map<std::string, double> travel = memberTravels(w, own);
    Vec3 aT = Vec3::UnitX();
    Vec3 zT = up;
    Vec3 anchorT = Vec3::Zero();
    Vec3 anchorW = Vec3::Zero();
    std::vector<PosedPart> parallels; // placed in the template's coordinates

    // Typed travel (a seat's members, a collet's): kept in range by the setup page.
    auto checkRanges = [&](const std::string& what) {
        for (const WorkholdingMember& m : w.members) {
            const double t = travel.contains(m.name) ? travel.at(m.name) : 0.0;
            if (t < m.minTravel - kTol || t > m.maxTravel + kTol) {
                throw userError(fmt::format("{} needs '{}' of '{}' to travel {:.3f} mm, outside "
                                            "its range of {:.3f} to {:.3f} mm",
                                            what, m.name, w.name, t, m.minTravel, m.maxTravel));
            }
        }
    };
    // Members closing on the stock: those that cannot reach it stop at the end of their travel
    // nearest it, and what it asks is said (refused unless posed as far as it goes).
    std::set<std::string> stopped;
    auto reach = [&](const std::function<WorkholdingReach()>& asked) {
        bool short_ = false;
        for (const WorkholdingMember& m : w.members) {
            const auto it = travel.find(m.name);
            const double t = it == travel.end() ? 0.0 : it->second;
            if (t < m.minTravel - kTol || t > m.maxTravel + kTol) {
                travel[m.name] = std::clamp(t, m.minTravel, m.maxTravel);
                stopped.insert(m.name);
                short_ = true;
            }
        }
        if (short_ && !out.outOfReach) {
            out.outOfReach = asked();
            if (!asFarAsItGoes) {
                throw userError(reachMessage(*out.outOfReach, LengthUnit::Millimeter));
            }
        }
        return short_;
    };
    const auto openingReach = [&](WorkholdingReach::Kind kind, double wanted) {
        return [&w, holding, &own, kind, wanted] {
            const auto range = openingRange(w, *holding, own);
            return WorkholdingReach{
                kind, wanted, range ? range->first : 0.0, range ? range->second : 0.0, {}};
        };
    };

    switch (holding->kind) {
    case HoldingKind::Jaws: {
        aT = holdingAxis(w, *holding, travel);
        out.opening = placement.jaws == JawSetting::OnStock ? out.stockWidth : placement.opening;
        travel = travelsForOpening(w, *holding, out.opening, own);
        if (reach(openingReach(WorkholdingReach::Kind::Open, out.opening))) {
            out.opening =
                std::clamp(out.opening, std::min(out.outOfReach->from, out.outOfReach->to),
                           std::max(out.outOfReach->from, out.outOfReach->to));
        } else if (out.opening < out.stockWidth - kTol) {
            out.warnings.push_back(fmt::format("the jaws of '{}' are {:.3f} mm apart, closer "
                                               "than the stock is wide ({:.3f} mm)",
                                               w.name, out.opening, out.stockWidth));
        }
        const Vec3 bT = up.cross(aT);
        const Vec3 pa = datumAt(w, holding->faceA, travel).point;
        const double grip = gripDepthInUse(w, *holding, placement);
        const double top = datumAt(w, holding->seat, travel).point.dot(up);
        anchorT = pa.dot(aT) * aT + (pa.dot(bT) + placement.shift) * bT + (top - grip) * up;
        anchorW = a0 * aW + 0.5 * (b0 + b1) * bW + z0 * Vec3::UnitZ();
        parallels = standingParallels(w, *holding, placement, Frame{Vec3::Zero(), aT, up}, travel);
        break;
    }
    case HoldingKind::Dovetail: {
        aT = holdingAxis(w, *holding, travel);
        const Vec3 bT = up.cross(aT);
        out.opening = placement.jaws == JawSetting::Opening ? placement.opening
                      : holding->tenonWidth > 0.0           ? holding->tenonWidth
                                                  : dovetailWidth(w, *holding, own, rotaryMount);
        travel = closedOnTenon(w, *holding, out.opening, own);
        if (!reach(openingReach(WorkholdingReach::Kind::Tenon, out.opening)) &&
            holding->fixedFlank != FixedFlank::None && !openingRange(w, *holding, own)) {
            // Flanks as modelled, one of them locating (DL-0127): the other must open to the
            // tenon. How far it closes onto it is not known.
            const double open = openingWith(w, *holding, aT, travel);
            if (open < out.opening - kTol) {
                out.outOfReach =
                    WorkholdingReach{WorkholdingReach::Kind::Tenon, out.opening, open, open, {}};
                if (!asFarAsItGoes) {
                    throw userError(reachMessage(*out.outOfReach, LengthUnit::Millimeter));
                }
            }
        }
        const double middle = tenonMiddle(w, *holding, aT, out.opening, travel);
        const Vec3 pa = datumAt(w, holding->faceA, travel).point;
        const double seat = datumAt(w, holding->seat, travel).point.dot(up);
        anchorT =
            middle * aT + (pa.dot(bT) + placement.shift) * bT + (seat - holding->tenonDepth()) * up;
        anchorW = 0.5 * (a0 + a1) * aW + 0.5 * (b0 + b1) * bW + z0 * Vec3::UnitZ();
        out.held = anchorT;
        if (const auto centre = centreAcross(w, *holding, aT, travel, rotaryMount);
            centre && std::abs(middle - *centre) > kOffCentreTolerance) {
            out.offCentre = fmt::format("the stock's middle is {:.3f} mm off the centre of '{}'",
                                        std::abs(middle - *centre), w.name);
            out.warnings.push_back(out.offCentre);
        }
        break;
    }
    case HoldingKind::Seat: {
        checkRanges("the setup's member travel");
        const DatumValue seat = datumAt(w, holding->seat, travel);
        zT = seat.direction.norm() > kTol ? seat.direction : up;
        Vec3 x = holding->xDatum.empty() ? Vec3(Vec3::UnitX())
                                         : datumAt(w, holding->xDatum, travel).direction;
        x -= x.dot(zT) * zT;
        if (x.norm() < kTol) {
            x = Vec3::UnitY() - Vec3::UnitY().dot(zT) * zT;
        }
        aT = x.normalized();
        anchorT = seat.point;
        auto pick = [](int i, double lo, double hi) {
            return i == 0 ? lo : i == 1 ? 0.5 * (lo + hi) : hi;
        };
        anchorW = pick(holding->anchor[0], a0, a1) * aW + pick(holding->anchor[1], b0, b1) * bW +
                  pick(holding->anchor[2], z0, z1) * Vec3::UnitZ();
        break;
    }
    case HoldingKind::Chuck: {
        if (placement.jawSet) {
            // A jaw set on the master jaws (DL-0069).
            if (!jawSet || !jawSet->jawSet) {
                throw userError("the setup's jaw set is not in the project");
            }
            if (!w.jawMount) {
                throw userError(fmt::format("'{}' has no jaw mount for jaw sets to go on", w.name));
            }
            if (!jawSetFits(w, *jawSet)) {
                out.warnings.push_back(fmt::format("jaw set '{}' is for '{}', and '{}' takes '{}'",
                                                   jawSet->name, jawSet->jawSet->interfaceName,
                                                   w.name, w.jawMount->interfaceName));
            }
            const JawSet& set = *jawSet->jawSet;
            const JawOption* option = set.findOption(placement.jawOption);
            if (!option) {
                throw userError(fmt::format("jaw set '{}' has no option '{}'", jawSet->name,
                                            placement.jawOption));
            }
            const bool outside = placement.grip == GripSide::Outside;
            const JawGeometry g = jawGeometry(w, *holding, *jawSet, *option);
            const bool soft = set.kind == JawSet::Kind::Soft;
            double held = 0.0;
            if (placement.jaws == JawSetting::Opening) {
                held = placement.opening;
            } else if (outside) {
                held = out.stockWidth;
            } else if (insideDiameter) {
                held = *insideDiameter;
            } else {
                throw userError("an inside grip needs the bore it grips: the stock has none where "
                                "it is held, so set the jaws' opening");
            }
            const WorkholdingMember& m1 = *w.findMember("Jaw 1");
            // Whether a step's face reaches the held diameter within master jaw 1's travel.
            const auto reaches = [&](const JawStep& st) {
                const double t = (0.5 * held - g.radius(datumAt(*jawSet, st.grip, {}).point, 0.0)) /
                                 g.radiusPerMm();
                return t >= m1.minTravel - kTol && t <= m1.maxTravel + kTol;
            };
            // The step: the setup's, else (Auto) the first that grips this way and reaches the
            // stock, else the first that grips this way; soft jaws: the first.
            const JawStep* step = nullptr;
            for (const JawStep& st : option->steps) {
                if (!placement.step.empty()) {
                    if (st.name == placement.step) {
                        step = &st;
                        break;
                    }
                } else if (soft) {
                    step = &st;
                    break;
                } else if (gripsOutside(g, *jawSet, st) == outside) {
                    if (!step) {
                        step = &st;
                    }
                    if (reaches(st)) {
                        step = &st;
                        break;
                    }
                }
            }
            const std::string entry = set.options.size() > 1
                                          ? fmt::format("{} ({})", jawSet->name, option->name)
                                          : jawSet->name;
            const char* way = outside ? "an outside diameter (OD)" : "an inside diameter (ID)";
            std::string refused;
            if (!step) {
                refused = placement.step.empty()
                              ? fmt::format("'{}' has no step that grips {}: choose another entry "
                                            "in Jaw set, or the other Part gripping",
                                            entry, way)
                              : fmt::format("'{}' has no step '{}'", entry, placement.step);
            } else if (!soft && gripsOutside(g, *jawSet, *step) != outside) {
                refused = fmt::format("step '{}' of '{}' does not grip {}: choose another step",
                                      step->name, entry, way);
            }
            if (!refused.empty()) {
                if (!asFarAsItGoes) {
                    throw userError(refused);
                }
                // Drawn where they stand, by their first step, so what is wrong can be seen.
                out.refusal = refused;
                step = &option->steps.front();
            }
            out.opening = held;
            JawPlacement jp;
            jp.jawSet = jawSet->name;
            jp.option = option->name;
            jp.step = step->name;
            jp.outside = outside;
            jp.gripDiameter = held;
            jp.minTravel = m1.minTravel;
            jp.maxTravel = m1.maxTravel;
            const Vec3 gripPoint = datumAt(*jawSet, step->grip, {}).point;
            const double perMm = g.radiusPerMm();
            jp.radiusPerMm = perMm;
            std::optional<JawCut> cut;
            double stopHeight = 0.0;
            // The diameters a step reaches over master jaw 1's travel.
            const auto stepReach = [&](WorkholdingReach::Kind kind, double wanted) {
                return [&g, &gripPoint, &m1, step, kind, wanted] {
                    return WorkholdingReach{kind, wanted, 2.0 * g.radius(gripPoint, m1.minTravel),
                                            2.0 * g.radius(gripPoint, m1.maxTravel), step->name};
                };
            };
            if (!out.refusal.empty()) {
                const auto now = travel.find("Jaw 1");
                jp.travel =
                    std::clamp(now == travel.end() ? 0.0 : now->second, m1.minTravel, m1.maxTravel);
                travel = memberTravels(w, {{"Jaw 1", jp.travel}});
                for (const WorkholdingMember& m : w.members) {
                    stopped.insert(m.name);
                }
                stopHeight = g.height(datumAt(*jawSet, step->stop, {}).point, jp.travel);
            } else if (!soft) {
                jp.travel = (0.5 * held - g.radius(gripPoint, 0.0)) / perMm;
                travel = memberTravels(w, {{"Jaw 1", jp.travel}});
                reach(stepReach(WorkholdingReach::Kind::Grip, held));
                jp.travel = travel.at("Jaw 1");
                stopHeight = g.height(datumAt(*jawSet, step->stop, {}).point, jp.travel);
            } else {
                const SoftBore bore = placement.softBore.value_or(SoftBore{});
                if (!(bore.depth > 0.0) || !(bore.clampDiameter > 0.0)) {
                    throw userError(fmt::format("soft jaws '{}' are not bored yet: say how deep, "
                                                "and the ring or plug they clamp while bored",
                                                jawSet->name));
                }
                const double d =
                    bore.diameter.value_or(outside ? held + bore.clearance : held - bore.clearance);
                if (!(d > 0.0)) {
                    throw userError(fmt::format("the soft jaws' bore of {:.3f} mm is no bore", d));
                }
                // Bored while clamping the ring on the step; then closed (or opened) on the work.
                std::vector<double> t{(0.5 * bore.clampDiameter - g.radius(gripPoint, 0.0)) / perMm,
                                      0.0};
                // The master jaws in their range while bored, and while holding the work.
                travel = memberTravels(w, {{"Jaw 1", t[0]}});
                reach(stepReach(WorkholdingReach::Kind::Clamp, bore.clampDiameter));
                t[0] = travel.at("Jaw 1");
                t[1] = t[0] + (0.5 * held - 0.5 * d) / perMm;
                travel = memberTravels(w, {{"Jaw 1", t[1]}});
                reach([&m1, &t, perMm, d, held] {
                    return WorkholdingReach{WorkholdingReach::Kind::Grip,
                                            held,
                                            d + 2.0 * perMm * (m1.minTravel - t[0]),
                                            d + 2.0 * perMm * (m1.maxTravel - t[0]),
                                            {}};
                });
                t[1] = travel.at("Jaw 1");
                jp.boringTravel = t[0];
                jp.travel = t[1];
                jp.boreDiameter = d;
                jp.boreDepth = bore.depth;
                jp.clampDiameter = bore.clampDiameter;
                const Vec3 front = datumAt(*jawSet, set.front, {}).point;
                const double bottom = g.height(front, t[0]) - bore.depth;
                stopHeight = bottom;
                const Transform3 back = g.jawToTemplate(t[0]).inverse();
                JawCut c;
                c.axisPoint = back * g.axisPoint;
                c.axisDirection = (back.linear() * g.axis).normalized();
                c.radius = 0.5 * d;
                c.from = bottom;
                c.bore = outside;
                cut = c;
            }
            travel = memberTravels(w, {{"Jaw 1", jp.travel}});
            if (!std::isfinite(placement.stopOffset)) {
                throw userError("the stock's distance out from the jaws' stop is no number");
            }
            if (soft && placement.stopOffset < 0.0) {
                throw userError("the stock cannot go in past the soft jaws' bore floor: bore them "
                                "deeper, or set the stock's end 0 or more out from the floor");
            }
            jp.stopZ = z0 - placement.stopOffset;
            // The stock's held end against the stop, as far out from it as set, or (negative) that
            // far in past it, on the axis. How far in it can go is the chuck's and the jaws' shape
            // (stockInTheWay, with the parts' models).
            aT = g.radial;
            zT = g.axis;
            anchorT = g.axisPoint + g.axis * (stopHeight + placement.stopOffset);
            jp.heldEnd = anchorT;
            jp.axis = zT;
            out.jaws = jp;
            anchorW = 0.5 * (a0 + a1) * aW + 0.5 * (b0 + b1) * bW + z0 * Vec3::UnitZ();
            const Transform3 inTemplate = Frame{anchorT, aT, zT}.toParent();
            const Transform3 inWcs = Frame{anchorW, aW, Vec3::UnitZ()}.toParent();
            out.travel = travel;
            out.templateToWcs = inWcs * inTemplate.inverse();
            out.parts = posedParts(w, out.templateToWcs, travel);
            for (PosedPart& part : out.parts) {
                part.outOfReach = stopped.contains(part.member);
            }
            std::erase_if(out.parts, [&](const PosedPart& p) {
                const WorkholdingPart* part = w.findPart(p.id);
                return part && part->topJaw;
            });
            const Transform3 onJaw1 = g.jawToTemplate(jp.travel);
            for (int k = 1; w.findMember(fmt::format("Jaw {}", k)); ++k) {
                const Transform3 toWcs = out.templateToWcs * masterTurn(w, g, k) * onJaw1;
                for (const WorkholdingPart& p : jawSet->parts) {
                    // One id per copy: views keep their models by id, and showed one jaw for all.
                    Uuid::Bytes copy = p.id.bytes();
                    copy[15] = static_cast<std::uint8_t>(copy[15] ^ (k - 1));
                    PosedPart posed{Uuid(copy),  fmt::format("Jaw {}: {}", k, p.name),
                                    p.sha256,    fmt::format("Jaw {}", k),
                                    p.colour,    p.collides,
                                    p.shown,     toWcs,
                                    std::nullopt};
                    posed.cut = cut;
                    posed.outOfReach = out.outOfReach.has_value() || !out.refusal.empty();
                    out.parts.push_back(std::move(posed));
                }
            }
            out.mount = out.templateToWcs *
                        (w.mount.empty() ? Vec3(Vec3::Zero()) : datumAt(w, w.mount, travel).point);
            return out;
        }
        // A bar on WCS Z through the stock's middle, its bottom end in the jaws.
        out.opening = placement.jaws == JawSetting::OnStock ? out.stockWidth : placement.opening;
        const OpeningFn opening = [&](const std::map<std::string, double>& t) {
            return openingWith(w, *holding, Vec3::Zero(), t);
        };
        if (driverOf(w, own, datumMember(w, holding->faceA), opening)) {
            travel = travelsForOpening(w, *holding, out.opening, own);
            if (reach(openingReach(WorkholdingReach::Kind::Grip, out.opening))) {
                out.opening =
                    std::clamp(out.opening, std::min(out.outOfReach->from, out.outOfReach->to),
                               std::max(out.outOfReach->from, out.outOfReach->to));
            }
        } else {
            // A collet chuck: the collet as modelled (no collet is resized or swapped), gripping
            // stock from its smallest diameter to its largest.
            checkRanges("the setup's member travel");
            if (out.opening > holding->maxDiameter + kTol ||
                out.opening < holding->minDiameter - kTol) {
                out.outOfReach = WorkholdingReach{WorkholdingReach::Kind::Collet,
                                                  out.opening,
                                                  holding->minDiameter,
                                                  holding->maxDiameter,
                                                  {}};
                if (!asFarAsItGoes) {
                    throw userError(reachMessage(*out.outOfReach, LengthUnit::Millimeter));
                }
                for (const WorkholdingPart& part : w.parts) {
                    stopped.insert(part.member); // the whole collet
                }
                out.opening = std::clamp(out.opening, holding->minDiameter,
                                         std::max(holding->minDiameter, holding->maxDiameter));
            }
        }
        if (!out.outOfReach && out.opening < out.stockWidth - kTol) {
            out.warnings.push_back(fmt::format("the chuck '{}' is open to {:.3f} mm, less than "
                                               "the stock's {:.3f} mm",
                                               w.name, out.opening, out.stockWidth));
        }
        const ChuckAxis axis = chuckAxis(w, *holding, travel);
        aT = holdingAxis(w, *holding, travel);
        zT = axis.direction;
        anchorT = axis.point;
        const double grip = placement.gripDepth.value_or(holding->gripDepth);
        anchorW = 0.5 * (a0 + a1) * aW + 0.5 * (b0 + b1) * bW + (z0 + grip) * Vec3::UnitZ();
        break;
    }
    }
    out.travel = travel;
    const Transform3 inTemplate = Frame{anchorT, aT, zT}.toParent();
    const Transform3 inWcs = Frame{anchorW, aW, Vec3::UnitZ()}.toParent();
    out.templateToWcs = inWcs * inTemplate.inverse();
    out.parts = posedParts(w, out.templateToWcs, travel);
    for (PosedPart& part : out.parts) {
        part.outOfReach = stopped.contains(part.member);
    }
    for (PosedPart& parallel : parallels) {
        parallel.toWcs = out.templateToWcs * parallel.toWcs;
        out.parts.push_back(std::move(parallel));
    }
    out.mount = out.templateToWcs *
                (w.mount.empty() ? Vec3(Vec3::Zero()) : datumAt(w, w.mount, travel).point);
    return out;
}

} // namespace

WorkholdingPose poseWorkholding(const WorkholdingTemplate& w, const SetupWorkholding& placement,
                                const geom3d::Aabb3& stockWcs, const WorkholdingTemplate* jawSet,
                                std::optional<double> insideDiameter, bool asFarAsItGoes,
                                bool rotaryMount) {
    const Mat3 frame = holdingFrame(placement.up);
    if (frame.isIdentity(1e-12)) {
        return poseUpright(w, placement, stockWcs, jawSet, insideDiameter, asFarAsItGoes,
                           rotaryMount);
    }
    // Posed upright in the holding frame (the stock's box turns exactly onto its axes), then
    // turned into the WCS.
    Transform3 toWcs = Transform3::Identity();
    toWcs.linear() = frame;
    const geom3d::Aabb3 inFrame =
        stockWcs.isEmpty() ? stockWcs : geom3d::transformed(stockWcs, toWcs.inverse());
    WorkholdingPose out =
        poseUpright(w, placement, inFrame, jawSet, insideDiameter, asFarAsItGoes, rotaryMount);
    out.templateToWcs = toWcs * out.templateToWcs;
    for (PosedPart& part : out.parts) {
        part.toWcs = toWcs * part.toWcs;
    }
    out.mount = toWcs * out.mount;
    return out;
}

std::array<const WorkholdingPart*, 2> softJawParts(const WorkholdingTemplate& w,
                                                   const StockHolding& h) {
    const auto partOf = [&](const std::string& face) -> const WorkholdingPart* {
        const WorkholdingDatum* d = w.findDatum(face);
        return d && d->part ? w.findPart(*d->part) : nullptr;
    };
    return {partOf(h.faceA), partOf(h.faceB)};
}

std::optional<int> fixedSoftJaw(const WorkholdingTemplate& w, const StockHolding& h) {
    const auto range = openingRange(w, h, {});
    if (!range || std::abs(range->second - range->first) < kTol) {
        return std::nullopt;
    }
    const auto atOne = travelsForOpening(w, h, range->first, {});
    const auto atOther = travelsForOpening(w, h, range->second, {});
    const auto moves = [&](const std::string& face) {
        const std::string member = datumMember(w, face);
        return atOne.contains(member) && atOther.contains(member) &&
               std::abs(atOne.at(member) - atOther.at(member)) > kTol;
    };
    const bool a = moves(h.faceA);
    const bool b = moves(h.faceB);
    return a == b ? std::nullopt : std::optional(a ? 1 : 0);
}

int softJawSolid(const Document& doc, const WorkholdingTemplate& w, const std::string& face) {
    const WorkholdingDatum* d = w.findDatum(face);
    const WorkholdingPart* part = d && d->part ? w.findPart(*d->part) : nullptr;
    if (!part) {
        throw userError("soft jaws need each jaw face picked on that jaw");
    }
    const cad::Model* model = doc.modelData(part->sha256);
    if (!model) {
        throw userError(fmt::format("the model of '{}' is not loaded", part->name));
    }
    // Worked out once per file and pick.
    static std::mutex lock;
    static std::map<std::string, int> known;
    const Vec3& at = d->signature.centroid;
    const std::string key =
        fmt::format("{}|{}|{}|{:.6f},{:.6f},{:.6f}", part->sha256, static_cast<int>(d->type),
                    d->index, at.x(), at.y(), at.z());
    const std::lock_guard<std::mutex> guard(lock);
    auto it = known.find(key);
    if (it == known.end()) {
        const auto index = cad::matchSubShape(*model, d->type, d->signature, d->index);
        const int solid = index ? cad::solidOf(*model, d->type, *index) : 0;
        it = known.emplace(key, solid == 0 ? -1 : model->info().solids == 1 ? 0 : solid).first;
    }
    if (it->second < 0) {
        throw userError(
            fmt::format("soft jaws need each jaw as a solid of its own, and the jaw of '{}' is not",
                        part->name));
    }
    return it->second;
}

WorkholdingPose poseInJaws(const WorkholdingTemplate& w, const StockHolding& h,
                           const std::map<std::string, double>& own, double opening) {
    WorkholdingPose out;
    out.holding = h.name;
    out.opening = opening;
    out.stockWidth = opening;
    std::set<std::string> stopped;
    if (const auto range = openingRange(w, h, own)) {
        const auto [low, high] = std::minmax(range->first, range->second);
        if (opening < low - kTol || opening > high + kTol) {
            stopped = {datumMember(w, h.faceA), datumMember(w, h.faceB)};
            out.outOfReach = WorkholdingReach{WorkholdingReach::Kind::Open, opening, low, high, {}};
            out.opening = std::clamp(opening, low, high);
        }
    }
    out.travel = travelsForOpening(w, h, out.opening, own);
    // The vise's other members: at the end of their travel, as in poseUpright.
    for (const WorkholdingMember& m : w.members) {
        double& t = out.travel[m.name];
        if (t < m.minTravel - kTol || t > m.maxTravel + kTol) {
            t = std::clamp(t, m.minTravel, m.maxTravel);
            stopped.insert(m.name);
            if (!out.outOfReach) {
                const auto range = openingRange(w, h, own);
                out.outOfReach = WorkholdingReach{WorkholdingReach::Kind::Open,
                                                  opening,
                                                  range ? range->first : 0.0,
                                                  range ? range->second : 0.0,
                                                  {}};
            }
        }
    }
    const Vec3 up = upOf(w);
    const Vec3 aT = holdingAxis(w, h, out.travel);
    const Vec3 bT = up.cross(aT);
    const Vec3 a = datumAt(w, h.faceA, out.travel).point;
    const Vec3 b = datumAt(w, h.faceB, out.travel).point;
    const Vec3 origin = 0.5 * (a + b).dot(aT) * aT + a.dot(bT) * bT +
                        datumAt(w, h.seat, out.travel).point.dot(up) * up;
    out.templateToWcs = Frame{origin, aT, up}.toParent().inverse();
    out.parts = posedParts(w, out.templateToWcs, out.travel);
    stopped.erase(""); // the vise's body
    for (PosedPart& part : out.parts) {
        part.outOfReach = stopped.contains(part.member);
    }
    out.mount = out.templateToWcs *
                (w.mount.empty() ? Vec3(Vec3::Zero()) : datumAt(w, w.mount, out.travel).point);
    return out;
}

Json toJson(const WorkholdingDatum& datum) {
    return datumJson(datum);
}

WorkholdingDatum datumFromJson(const Json& j) {
    try {
        return datumFrom(j);
    } catch (const std::bad_optional_access&) {
        throw Error(ErrorCode::Parse, "unknown enumeration value in a workholding datum");
    }
}

DatumValue workholdingPoint(const Document& doc, const Setup& setup,
                            const WorkholdingDatum& datum) {
    const auto pose = setupWorkholdingPose(doc, setup);
    const WorkholdingTemplate* t =
        setup.workholding ? doc.project().findWorkholding(setup.workholding->templateId) : nullptr;
    if (!pose || !t) {
        throw userError("the setup has no workholding");
    }
    // As a datum of the template, so offsets, members and picks work as there.
    WorkholdingTemplate w = *t;
    WorkholdingDatum d = datum;
    d.name = "\x01point"; // never a template datum's name
    if (d.kind == DatumKind::Picked && (!d.part || !w.findPart(*d.part))) {
        throw userError("the point was picked on a part the workholding no longer has");
    }
    w.datums.push_back(d);
    const DatumValue v = datumAt(w, d.name, pose->travel);
    const Transform3 toProject = setup.wcs.toParent() * pose->templateToWcs;
    return {toProject * v.point, (toProject.linear() * v.direction).normalized()};
}

namespace {

/// In soft jaws (DL-0069), the length of the stock in them from its held end: the depth bored less
/// how far the stock stands out from the bore's floor. None without soft jaws or a depth bored.
std::optional<double> softJawLength(const Document& doc, const SetupWorkholding& sw) {
    if (!sw.jawSet || !sw.softBore || sw.softBore->depth <= 0.0) {
        return std::nullopt;
    }
    const WorkholdingTemplate* set = doc.project().findWorkholding(*sw.jawSet);
    if (!set || !set->jawSet || set->jawSet->kind != JawSet::Kind::Soft) {
        return std::nullopt;
    }
    // Never more than the depth bored: the stock does not go in past the bore's floor.
    return sw.softBore->depth - std::max(sw.stopOffset, 0.0);
}

/// How far from its held end the length a chuck closes on starts: a jaw set's stock set in past
/// its stop (DL-0069) is gripped from the stop out; otherwise 0.
double gripFrom(const SetupWorkholding& sw) {
    return sw.jawSet ? std::max(-sw.stopOffset, 0.0) : 0.0;
}

/// The length of the stock a chuck closes on, from where it starts (gripFrom): in soft jaws, as
/// above; otherwise the grip length.
double gripLength(const Document& doc, const SetupWorkholding& sw, const StockHolding* held) {
    if (const std::optional<double> soft = softJawLength(doc, sw)) {
        return *soft;
    }
    return sw.gripDepth.value_or(held ? held->gripDepth : 0.0);
}

/// How far a line of the posed workholding (template coordinates: a chuck's axis, the middle of
/// the stock a dovetail holds, along up) is off the innermost rotary axis carrying the work, as
/// the setup's placement puts it on the machine (DL-0100, DL-0127), and that axis's name. Nullopt
/// when no rotary axis carries the work or the line lies across it (a chuck standing on a 4th
/// axis machine's table).
std::optional<std::pair<double, std::string>>
offRotaryAxis(const Document& doc, const Setup& setup, const WorkholdingPose& pose,
              const machine::Machine& machine, const Vec3& pointT, const Vec3& directionT) {
    Setup placed = setup;
    // withPlacedWorkholding without posing the workholding again.
    const MountPoint mountPoint =
        placed.placement ? placed.placement->mountPoint : MountPoint::WcsOrigin;
    if (mountPoint == MountPoint::WorkholdingDatum) {
        placed.placement->workPoint = setup.wcs.toParent() * pose.mount;
        placed.placement->mountPoint = MountPoint::Picked;
    } else if (mountPoint == MountPoint::WorkholdingBox) {
        // The box of the fixtures and of this pose, along the stock's axes.
        const Mat3 axes = stockAxesOf(setup);
        geom3d::Aabb3 box;
        for (const Uuid& id : setup.fixtures) {
            if (const auto b = doc.modelBoxBounds(id, axes); b && !b->isEmpty()) {
                box.extend(*b);
            }
        }
        for (const PosedPart& part : pose.parts) {
            const cad::Model* m = posedPartModel(doc, part);
            const geom3d::Aabb3 local = m ? m->info().bounds : geom3d::Aabb3{};
            for (int c = 0; c < 8 && !local.isEmpty(); ++c) {
                box.extend(axes.transpose() * (setup.wcs.toParent() * part.toWcs *
                                               Vec3((c & 1) ? local.max.x() : local.min.x(),
                                                    (c & 2) ? local.max.y() : local.min.y(),
                                                    (c & 4) ? local.max.z() : local.min.z())));
            }
        }
        if (box.isEmpty()) {
            return std::nullopt;
        }
        Vec3 along;
        for (int k = 0; k < 3; ++k) {
            const int at = placed.placement->mountBox[static_cast<std::size_t>(k)];
            along[k] = at <= 0   ? box.min[k]
                       : at >= 2 ? box.max[k]
                                 : 0.5 * (box.min[k] + box.max[k]);
        }
        placed.placement->workPoint = axes * along;
        placed.placement->mountPoint = MountPoint::Picked;
    } else if (placed.placement && placed.placement->resolvedFromWork()) {
        try {
            placed = withPlacedWorkholding(doc, setup); // the stock's or the part's box
        } catch (const Error&) {
            return std::nullopt; // the placement says why
        }
    }
    const machine::MachineModel model = machine::effectiveModel(machine);
    std::string name;
    const auto line = machine::rotaryLineOf(model, placementOf(placed, machine).carrier, &name);
    if (!line) {
        return std::nullopt;
    }
    const Transform3 toModel = workMount(placed, machine).wcs * pose.templateToWcs;
    const Vec3 d = (toModel.linear() * directionT).normalized();
    const Vec3 along = line->direction.normalized();
    if (std::abs(std::abs(d.dot(along)) - 1.0) > 1e-6) {
        return std::nullopt;
    }
    Vec3 off = toModel * pointT - line->point;
    off -= off.dot(along) * along;
    return std::pair{off.norm(), name};
}

/// The stock frame (the setup's stock axes at the WCS origin, DL-0103) in the WCS: what the
/// workholding is posed in. Exactly the identity when the stock lies along the WCS axes.
Transform3 stockFrameInWcs(const Setup& setup) {
    Transform3 t = Transform3::Identity();
    if (setup.stockAxes) {
        const Mat3 turn =
            setup.wcs.normalized().toParent().linear().transpose() * setup.stockAxes->matrix();
        if (!turn.isIdentity(1e-12)) {
            t.linear() = turn;
        }
    }
    return t;
}

/// A vise with soft jaws that are generated (DL-0145), as they were cut: around the part, closed
/// on it with the finished jaws in place of the blanks, or, in the setup that cuts them, open to
/// their gap about the blanks, which are its stock. Nullopt for any other.
std::optional<WorkholdingPose> posedWithSoftJaws(const Document& doc, const Setup& setup,
                                                 const WorkholdingTemplate& w) {
    const SetupWorkholding& sw = *setup.workholding;
    const StockHolding* h = holdingUsed(w, sw);
    const std::optional<Uuid> id = sw.cutsJaws   ? sw.cutsJaws
                                   : sw.softJaws ? sw.softJaws->model
                                                 : std::nullopt;
    const ModelEntry* jaws = id ? doc.project().findModel(*id) : nullptr;
    const ModelEntry* part = setup.modelId ? doc.project().findModel(*setup.modelId) : nullptr;
    if (!h || !hasSoftJaws(w, *h) || !jaws || !jaws->softJaws || (!sw.cutsJaws && !part)) {
        return std::nullopt;
    }
    const SoftJawsSpec& spec = *jaws->softJaws;
    WorkholdingPose pose =
        poseInJaws(w, *h, sw.travel, sw.cutsJaws ? spec.gap : spec.gap - 2.0 * spec.clearance);
    const Transform3 toWcs =
        setup.wcs.toParent().inverse() *
        (sw.cutsJaws ? jaws->placement.toParent()
                     : part->placement.toParent() * spec.partAt.toParent().inverse());
    const WorkholdingPose atGap = poseInJaws(w, *h, sw.travel, spec.gap);
    const auto blanks = softJawParts(w, *h);
    const auto isBlank = [&](const PosedPart& p, std::size_t j) {
        return blanks[j] && p.id == blanks[j]->id;
    };
    std::vector<PosedPart> bodies;
    for (std::size_t j = 0; j < blanks.size(); ++j) {
        const auto jaw = std::find_if(pose.parts.begin(), pose.parts.end(),
                                      [&](const PosedPart& p) { return isBlank(p, j); });
        if (jaw == pose.parts.end()) {
            continue;
        }
        int solid = spec.blanks[j].solid; // the one that was cut, whatever is picked by now
        if (jaw->sha256 != spec.blanks[j].sha256) {
            try {
                solid = softJawSolid(doc, w, j == 0 ? h->faceA : h->faceB);
            } catch (const Error&) {
                // the vise was changed: out of date, said below
            }
        }
        if (solid > 0) { // the rest of the vise's body stays
            bodies.push_back(*jaw);
            bodies.back().withoutSolid = solid;
            bodies.back().toWcs = toWcs * jaw->toWcs;
            Uuid::Bytes other = jaw->id.bytes(); // views keep their models by id
            other[15] = static_cast<std::uint8_t>(other[15] ^ 0x80);
            jaw->id = Uuid(other);
        }
        if (sw.cutsJaws) {
            pose.parts.erase(jaw);
            continue;
        }
        jaw->sha256 = jaws->sha256;
        jaw->jawSide = j == 0 ? -1 : 1;
        jaw->jawsModel = jaws->id;
        // In from where it was cut, with the face it was cut on, and along the jaws as its member
        // goes: a direction typed in the library need not be square to them.
        Vec3 in = Vec3::Zero();
        for (const PosedPart& p : atGap.parts) {
            if (isBlank(p, j)) {
                in = jaw->toWcs.translation() - p.toWcs.translation();
            }
        }
        in.x() = -jaw->jawSide * 0.5 * (spec.gap - pose.opening);
        jaw->toWcs = Transform3::Identity();
        jaw->toWcs.translation() = in;
    }
    for (PosedPart& p : pose.parts) {
        p.toWcs = toWcs * p.toWcs;
    }
    pose.parts.insert(pose.parts.end(), bodies.begin(), bodies.end());
    pose.templateToWcs = toWcs * pose.templateToWcs;
    pose.mount = toWcs * pose.mount;
    if (softJawsOutOfDate(doc, setup)) {
        pose.warnings.emplace_back("the soft jaws are out of date: generate them again");
    }
    return pose;
}

/// The frame a mill's workholding is posed in (project frame): along the stock's axes (DL-0103),
/// its up along Z.
Transform3 posingFrame(const Setup& setup) {
    Transform3 up = Transform3::Identity();
    up.linear() = holdingFrame(setup.workholding->up);
    return setup.wcs.toParent() * stockFrameInWcs(setup) * up;
}

/// `box`, the stock's box in posingFrame, with its bottom and its width between the jaws as the
/// earlier setups left them: the width over the depth that is in the jaws. Along the jaws it stays,
/// so the stock stays where it was in them.
geom3d::Aabb3 closedOnWhatIsLeft(geom3d::Aabb3 box, const sim::Stock& left, int across,
                                 double depth) {
    double bottom = std::numeric_limits<double>::infinity();
    const sim::DexelGrid& up = left.grid(2);
    for (int j = 0; j < up.nv(); ++j) {
        for (int i = 0; i < up.nu(); ++i) {
            if (const sim::IntervalList& ray = up.ray(i, j); !ray.empty()) {
                bottom = std::min(bottom, static_cast<double>(ray.front().lo));
            }
        }
    }
    double lo = std::numeric_limits<double>::infinity();
    double hi = -lo;
    const sim::DexelGrid& g = left.grid(across);
    const double top = bottom + std::max(depth, g.spacing());
    for (int j = 0; j < g.nv(); ++j) {
        for (int i = 0; i < g.nu(); ++i) {
            const double z = g.uAxis() == 2 ? g.u(i) : g.v(j);
            const sim::IntervalList& ray = g.ray(i, j);
            if (z >= bottom && z <= top && !ray.empty()) {
                lo = std::min(lo, static_cast<double>(ray.front().lo));
                hi = std::max(hi, static_cast<double>(ray.back().hi));
            }
        }
    }
    if (lo < hi) {
        box.min.z() = bottom;
        box.min[across] = lo;
        box.max[across] = hi;
    }
    return box;
}

/// The setup's workholding placed around its stock, without the check of a chuck on a rotary
/// axis (posedForSetup).
std::optional<WorkholdingPose> posedAroundStock(const Document& doc, const Setup& setup,
                                                bool onlyIfKept) {
    if (const Setup* source = workholdingSource(doc.project(), setup)) {
        // Kept from the source setup (DL-0101): where it closed there, on that setup's stock, at
        // the same place in the project (the stock, part and workholding are one clamped unit),
        // in this setup's WCS. Not closed again on what the source left.
        std::optional<WorkholdingPose> pose = posedAroundStock(doc, *source, onlyIfKept);
        if (!pose) {
            return pose;
        }
        const Transform3 move = setup.wcs.toParent().inverse() * source->wcs.toParent();
        pose->templateToWcs = move * pose->templateToWcs;
        for (PosedPart& part : pose->parts) {
            part.toWcs = move * part.toWcs;
        }
        pose->mount = move * pose->mount;
        if (pose->jaws) {
            // Along the workholding's up, now from this setup's WCS origin.
            const SetupWorkholding sw = source->workholding.value_or(SetupWorkholding{});
            const machine::Machine* machine = findMachineFor(doc.project(), *source);
            const Vec3 up = machine && machine->isLathe()
                                ? Vec3(Vec3::UnitZ())
                                : Vec3(stockFrameInWcs(*source).linear() * sw.up.normalized());
            pose->jaws->stopZ += move.translation().dot(move.linear() * up);
        }
        return pose;
    }
    if (!setup.workholding) {
        return std::nullopt;
    }
    const WorkholdingTemplate* w = doc.project().findWorkholding(setup.workholding->templateId);
    if (!w) {
        throw userError("the setup's workholding is no longer in the project");
    }
    if (auto pose = posedWithSoftJaws(doc, setup, *w)) {
        return pose;
    }
    // Prepared stock as its box: the same bounds, and the fixture shows where it holds even when
    // the tenon does not fit the stock.
    std::optional<geom3d::Mesh> stock = stockMeshInWcs(doc, setup, false);
    if (!stock) {
        throw userError("the workholding needs the setup's stock, which cannot be resolved");
    }
    const machine::Machine* machine = findMachineFor(doc.project(), setup);
    // Posed along the stock's axes (DL-0103), not the WCS's: the WCS turns without moving it. What
    // is called the WCS below is the stock frame until the pose is taken into the WCS at the end.
    // A lathe's stock lies along its WCS.
    const Transform3 stockInWcs =
        machine && machine->isLathe() ? Transform3::Identity() : stockFrameInWcs(setup);
    const bool turned = !stockInWcs.linear().isIdentity(0.0);
    if (turned) {
        stock->transform(stockInWcs.inverse());
    }
    const StockHolding* held = setup.workholding->holding.empty()
                                   ? (w->holdings.empty() ? nullptr : &w->holdings.front())
                                   : w->findHolding(setup.workholding->holding);
    // A lathe's workholding stands on its spindle axis, WCS Z, whatever the setup says.
    SetupWorkholding sw = *setup.workholding;
    if (machine && machine->isLathe()) {
        sw.up = Vec3::UnitZ();
    }
    // The workholding's frame (DL-0100): its up along Z. Exact for the six axes it may lie on.
    Transform3 toWcs = Transform3::Identity();
    toWcs.linear() = holdingFrame(sw.up);
    geom3d::Aabb3 bounds;
    // On a lathe, stock from an earlier setup is what that setup left (DL-0044): a chuck closes on
    // what is there in its jaws, not on the bar it was.
    if (setup.stock.kind != StockKind::FromSetup || !machineFor(doc.project(), setup).isLathe()) {
        geom3d::Mesh inFrame = *stock;
        inFrame.transform(toWcs.inverse());
        bounds = inFrame.bounds();
        // A chuck or collet (on a mill as on a lathe) closes on the stock where it is held: its
        // width and middle over the length in its jaws from its held end (its bottom, below the
        // workholding's up), not its largest. That is the grip length; in soft jaws, the depth
        // bored less how far the stock stands out from the bore's floor. A hard jaw set's step
        // holds the stock as a whole, as before.
        const double inJawsLength = gripLength(doc, sw, held);
        if (held && held->kind == HoldingKind::Chuck && (!sw.jawSet || softJawLength(doc, sw)) &&
            inJawsLength > 0.0) {
            const geom3d::Aabb3 inJaws = boundsBetween(
                inFrame, bounds.min.z(), bounds.min.z() + std::max(inJawsLength, 0.1));
            if (!inJaws.isEmpty()) {
                bounds.min.head<2>() = inJaws.min.head<2>();
                bounds.max.head<2>() = inJaws.max.head<2>();
            }
        }
        // A vise closes on what the earlier setups left between its jaws (DL-0150), not on the
        // block it was.
        if (closesOnCarriedStock(doc.project(), setup)) {
            CancelToken never;
            if (const auto left = stockLeftByEarlierSetups(doc, setup, posingFrame(setup),
                                                           onlyIfKept ? nullptr : &never)) {
                bounds = closedOnWhatIsLeft(bounds, left->stock, sw.rotation % 180 == 0 ? 0 : 1,
                                            gripDepthInUse(*w, *held, sw));
            }
        }
        bounds = geom3d::transformed(bounds, toWcs);
    } else {
        CancelToken never;
        const geom2d::Regions carried = latheGeometry(doc, setup, never).stock;
        geom2d::Aabb2 all;
        for (const auto& r : carried) {
            all.extend(r.bounds());
        }
        double radius = all.max.y();
        // A chuck closes on what is there over the length in its jaws, as above.
        if (held && held->kind == HoldingKind::Chuck) {
            const double grip = gripLength(doc, *setup.workholding, held);
            const double from = all.min.x() + gripFrom(*setup.workholding);
            geom2d::Aabb2 gripped;
            for (const auto& r :
                 geom2d::intersect(carried,
                                   {{geom2d::Polyline::rectangle(
                                         Vec2(from, -1.0), Vec2(from + grip, all.max.y() + 1.0)),
                                     {}}},
                                   {1e-3})) {
                gripped.extend(r.bounds());
            }
            if (!gripped.isEmpty()) {
                radius = gripped.max.y();
            }
        }
        bounds = {};
        bounds.extend(Vec3(-radius, -radius, all.min.x()));
        bounds.extend(Vec3(radius, radius, all.max.x()));
    }
    // A jaw set (DL-0069), and for an inside grip the bore the stock has where it is held.
    const WorkholdingTemplate* jawSet = nullptr;
    std::optional<double> inside;
    if (const auto& id = setup.workholding->jawSet) {
        jawSet = doc.project().findWorkholding(*id);
        if (setup.workholding->grip == GripSide::Inside &&
            setup.workholding->jaws == JawSetting::OnStock &&
            machineFor(doc.project(), setup).isLathe()) {
            CancelToken never;
            const geom2d::Regions stockNow = latheGeometry(doc, setup, never).stock;
            geom2d::Aabb2 all;
            for (const auto& r : stockNow) {
                all.extend(r.bounds());
            }
            const double grip = setup.workholding->gripDepth.value_or(held ? held->gripDepth : 0.0);
            // From the stop out, for stock set in past it.
            const double from = all.min.x() + gripFrom(*setup.workholding);
            geom2d::Aabb2 gripped;
            for (const auto& r : geom2d::intersect(
                     stockNow,
                     {{geom2d::Polyline::rectangle(
                           Vec2(from, -1.0), Vec2(from + std::max(grip, 0.1), all.max.y() + 1.0)),
                       {}}},
                     {1e-3})) {
                gripped.extend(r.bounds());
            }
            if (!gripped.isEmpty() && gripped.min.y() > 1e-3) {
                inside = 2.0 * gripped.min.y();
            }
        }
    }
    WorkholdingPose pose = poseWorkholding(*w, sw, bounds, jawSet, inside, true,
                                           held && held->kind == HoldingKind::Dovetail &&
                                               onRotaryMount(doc.project(), setup));
    if (turned) {
        pose.templateToWcs = stockInWcs * pose.templateToWcs;
        for (PosedPart& part : pose.parts) {
            part.toWcs = stockInWcs * part.toWcs;
        }
        pose.mount = stockInWcs * pose.mount;
    }
    if (held && pose.refusal.empty()) {
        const LengthUnit unit = doc.project().displayUnit;
        const double thickness = sw.parallelThickness;
        pose.refusal = parallelHeightProblem(*w, *held, sw, unit);
        if (pose.refusal.empty()) {
            pose.refusal = parallelThicknessProblem(*w, *held, sw, unit);
        }
        if (pose.refusal.empty() && takesParallels(*w, *held) &&
            sw.parallelHeight.value_or(0.0) > 0.0 && 2.0 * thickness > pose.opening + kTol) {
            pose.refusal =
                fmt::format("two parallels {} thick do not fit between jaws {} apart",
                            parallelText(thickness, unit), parallelText(pose.opening, unit));
        }
    }
    return pose;
}

/// A workholding part's model as triangles, its own coordinates: made once per file (a part with
/// a cut, soft jaws, each time).
std::shared_ptr<const geom3d::Mesh> partMesh(const Document& doc, const PosedPart& part) {
    const cad::Model* model = posedPartModel(doc, part);
    if (!model) {
        return nullptr;
    }
    // Fine enough that a round face's chords stay within the clearance stockInTheWay allows.
    const cad::TessellationOptions fine{0.01, 0.1};
    if (part.cut || part.box || part.jawSide != 0) {
        return std::make_shared<const geom3d::Mesh>(cad::tessellate(*model, fine));
    }
    static std::mutex lock;
    static std::map<std::string, std::shared_ptr<const geom3d::Mesh>> made;
    const std::lock_guard<std::mutex> guard(lock);
    auto& mesh = made[fmt::format("{}|{}", part.sha256, part.withoutSolid)];
    if (!mesh) {
        mesh = std::make_shared<const geom3d::Mesh>(cad::tessellate(*model, fine));
    }
    return mesh;
}

/// A point of the stock or of a part about the chuck's axis: how far it is in front of the
/// stock's held end (along the axis, out of the chuck), and where it is across the axis.
struct AxialPoint {
    double h = 0.0;
    Vec2 q = Vec2::Zero();
};

/// The part of a convex polygon (or a segment, two points) from `lo` to `hi` in front of the held
/// end; empty when none of it is there.
std::vector<AxialPoint> clippedToBand(const std::vector<AxialPoint>& polygon, double lo,
                                      double hi) {
    const auto clip = [](const std::vector<AxialPoint>& in, double at, bool above) {
        std::vector<AxialPoint> out;
        for (std::size_t i = 0; i < in.size(); ++i) {
            const AxialPoint& a = in[i];
            const AxialPoint& b = in[(i + 1) % in.size()];
            const bool aIn = above ? a.h >= at : a.h <= at;
            const bool bIn = above ? b.h >= at : b.h <= at;
            if (aIn) {
                out.push_back(a);
            }
            if (aIn != bIn) {
                const double t = (at - a.h) / (b.h - a.h);
                out.push_back({at, a.q + t * (b.q - a.q)});
            }
        }
        return out;
    };
    return clip(clip(polygon, lo, true), hi, false);
}

/// The distance from the axis to a convex polygon across it (0 when it covers the axis).
double distanceFromAxis(const std::vector<AxialPoint>& polygon) {
    const auto cross = [](const Vec2& a, const Vec2& b) {
        return a.x() * b.y() - a.y() * b.x();
    };
    const std::size_t n = polygon.size();
    if (n == 0) {
        return std::numeric_limits<double>::infinity();
    }
    double area = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        area += cross(polygon[i].q, polygon[(i + 1) % n].q);
    }
    if (n >= 3 && std::abs(area) > 1e-12) {
        bool positive = true;
        bool negative = true;
        for (std::size_t i = 0; i < n; ++i) {
            const Vec2& a = polygon[i].q;
            const double c = cross(polygon[(i + 1) % n].q - a, -a);
            positive = positive && c >= 0.0;
            negative = negative && c <= 0.0;
        }
        if (positive || negative) {
            return 0.0;
        }
    }
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2& a = polygon[i].q;
        const Vec2 ab = polygon[(i + 1) % n].q - a;
        const double len2 = ab.squaredNorm();
        const double t = len2 > 0.0 ? std::clamp(-a.dot(ab) / len2, 0.0, 1.0) : 0.0;
        nearest = std::min(nearest, (a + t * ab).norm());
    }
    return nearest;
}

/// The stock's outside radius about the chuck's axis from its held end: its surface in pieces,
/// sorted into slices along the axis, and in each slice the farthest it comes from the axis there.
class StockProfile {
public:
    explicit StockProfile(double length) {
        // 0.1 mm slices, coarser for very long stock.
        step_ = std::max(0.1, length / 20000.0);
        const auto n = static_cast<std::size_t>(std::ceil(std::max(length, 0.0) / step_)) + 1;
        outside_.assign(n, 0.0);
        inSlice_.assign(n, {});
    }
    /// Takes in a piece of the stock's surface: a triangle, or a segment of its outline about
    /// the axis.
    void add(const std::vector<AxialPoint>& piece) {
        double lo = std::numeric_limits<double>::infinity();
        double hi = -lo;
        for (const AxialPoint& p : piece) {
            lo = std::min(lo, p.h);
            hi = std::max(hi, p.h);
        }
        const std::size_t index = pieces_.size();
        bool kept = false;
        for (std::size_t k = sliceOf(lo); k < outside_.size() && bottom(k) <= hi; ++k) {
            const std::vector<AxialPoint> in = clippedToBand(piece, bottom(k), bottom(k + 1));
            if (in.empty()) {
                continue;
            }
            for (const AxialPoint& p : in) {
                outside_[k] = std::max(outside_[k], p.q.norm());
                largest_ = std::max(largest_, outside_[k]);
            }
            inSlice_[k].push_back(index);
            kept = true;
        }
        if (kept) {
            pieces_.push_back(piece);
        }
    }
    /// Done taking pieces in: indexes the slices for outside() over long stretches.
    void finish() {
        most_.assign(1, outside_);
        for (std::size_t w = 1; 2 * w <= outside_.size(); w *= 2) {
            const std::vector<double>& below = most_.back();
            std::vector<double> level(outside_.size() - 2 * w + 1);
            for (std::size_t k = 0; k < level.size(); ++k) {
                level[k] = std::max(below[k], below[k + w]);
            }
            most_.push_back(std::move(level));
        }
    }
    /// The farthest the stock's surface comes from the axis from `lo` to `hi` (within one slice
    /// or across many): exact, from its pieces.
    double outside(double lo, double hi) const {
        const std::size_t first = sliceOf(lo);
        const std::size_t last = std::min(sliceOf(hi), outside_.size() - 1);
        if (first > last) {
            return 0.0;
        }
        const auto in = [&](std::size_t k) {
            if (bottom(k) >= lo && bottom(k + 1) <= hi) {
                return outside_[k]; // the whole slice
            }
            double r = 0.0;
            for (const std::size_t i : inSlice_[k]) {
                for (const AxialPoint& p : clippedToBand(pieces_[i], lo, hi)) {
                    r = std::max(r, p.q.norm());
                }
            }
            return r;
        };
        double r = std::max(in(first), in(last));
        if (last > first + 1) {
            // The whole slices between: the larger of two stretches of a power of two covering
            // them.
            const std::size_t a = first + 1;
            const std::size_t n = last - a;
            std::size_t level = 0;
            while ((std::size_t{2} << level) <= n) {
                ++level;
            }
            r = std::max({r, most_[level][a], most_[level][last - (std::size_t{1} << level)]});
        }
        return r;
    }
    std::size_t slices() const noexcept { return outside_.size(); }
    double bottom(std::size_t k) const noexcept { return step_ * static_cast<double>(k); }
    double length() const noexcept { return bottom(slices()); }
    double outside(std::size_t k) const noexcept { return outside_[k]; }
    double largest() const noexcept { return largest_; }
    std::size_t sliceOf(double h) const noexcept {
        return h <= 0.0 ? 0 : static_cast<std::size_t>(std::floor(h / step_));
    }

private:
    double step_ = 0.1;
    std::vector<double> outside_;
    std::vector<std::vector<AxialPoint>> pieces_;
    std::vector<std::vector<std::size_t>> inSlice_; ///< Per slice, the pieces that reach into it.
    /// Level n: the most of outside_ over 2^n slices from each slice on (finish()).
    std::vector<std::vector<double>> most_;
    double largest_ = 0.0;
};

/// The setup's stock about the chuck's axis, from its held end. On a lathe, the stock it turns
/// (latheGeometry: round, what an earlier setup left, DL-0044); elsewhere the stock's own shape.
/// `toTemplate` takes the WCS into the chuck template; `heldEnd` and `axis` are in it.
StockProfile stockProfile(const Document& doc, const Setup& setup, const Transform3& toTemplate,
                          const Vec3& heldEnd, const Vec3& axis, const Vec3& u, const Vec3& v) {
    const auto at = [&](const Vec3& wcs) {
        const Vec3 p = toTemplate * wcs - heldEnd;
        return AxialPoint{p.dot(axis), Vec2(p.dot(u), p.dot(v))};
    };
    if (machineFor(doc.project(), setup).isLathe()) {
        // The lathe plane: X along the spindle axis (WCS Z), Y the radius.
        CancelToken never;
        const geom2d::Regions carried = latheGeometry(doc, setup, never).stock;
        std::vector<std::array<AxialPoint, 2>> segments;
        double length = 0.0;
        const auto outline = [&](const geom2d::Polyline& line) {
            const auto& vs = line.vertices();
            const std::size_t n = line.isClosed() ? vs.size() : vs.size() - 1;
            for (std::size_t i = 0; i < n && vs.size() >= 2; ++i) {
                const geom2d::Vertex& a = vs[i];
                const geom2d::Vertex& b = vs[(i + 1) % vs.size()];
                std::vector<Vec2> points{a.p};
                if (const auto arc = geom2d::arcFromBulge(a.p, b.p, a.bulge)) {
                    for (int s = 1; s < 32; ++s) {
                        points.push_back(arc->pointAt(s / 32.0));
                    }
                }
                points.push_back(b.p);
                for (std::size_t s = 0; s + 1 < points.size(); ++s) {
                    std::array<AxialPoint, 2> seg{at(Vec3(0.0, 0.0, points[s].x())),
                                                  at(Vec3(0.0, 0.0, points[s + 1].x()))};
                    seg[0].q = Vec2(std::abs(points[s].y()), 0.0);
                    seg[1].q = Vec2(std::abs(points[s + 1].y()), 0.0);
                    length = std::max({length, seg[0].h, seg[1].h});
                    segments.push_back(seg);
                }
            }
        };
        for (const geom2d::Region& r : carried) {
            outline(r.outer);
            for (const geom2d::Polyline& hole : r.holes) {
                outline(hole);
            }
        }
        StockProfile profile(length);
        for (const auto& seg : segments) {
            profile.add({seg[0], seg[1]});
        }
        profile.finish();
        return profile;
    }
    const std::optional<geom3d::Mesh> stock = stockMeshInWcs(doc, setup, false);
    if (!stock) {
        throw userError("the workholding needs the setup's stock, which cannot be resolved");
    }
    double length = 0.0;
    for (const Vec3& p : stock->vertices) {
        length = std::max(length, at(p).h);
    }
    StockProfile profile(length);
    for (const geom3d::Mesh::Triangle& t : stock->triangles) {
        profile.add(
            {at(stock->vertices[t[0]]), at(stock->vertices[t[1]]), at(stock->vertices[t[2]])});
    }
    profile.finish();
    return profile;
}

/// A jaw set's stock set in past its stop (DL-0069): the part of the chuck or the jaws in its way,
/// as the parts are modelled, and how far in the stock can go before it is. The stock is its
/// surface about the chuck's axis from its held end (StockProfile; an inside grip's stock from the
/// diameter gripped out). A part is in its way where a piece of it comes nearer the axis than the
/// stock's surface over the same stretch of the axis (and farther than an inside grip's bore): the
/// stretch is a slice (0.1 mm), halved where the stock's surface changes within it, down to 1 µm.
/// So a shoulder of the stock beside a face of a part is told apart from it to within 1 µm, and
/// what is in the way is never missed. A chuck body with a bore the stock fits through is not in
/// its way, nor are the faces that grip it.
/// The stock goes in from the stop: the parts that stay put (the chuck's base, no member) are in
/// its way wherever it passes them on its way in, so a collar that cannot go through the bore is
/// stopped on the body even where it would end up past it, or inside it. The jaws open to let it
/// by, so they are in its way only where it ends up. How far in it can go is found by halving the
/// depth, to 0.01 µm: for the parts that stay put, to where it first meets one on its way in. The
/// part named is the one in its way just past that. Nullopt when nothing is in the way, or the
/// stock is not set in past the stop.
std::optional<WorkholdingReach> stockInTheWay(const Document& doc, const Setup& setup,
                                              WorkholdingPose& pose) {
    const SetupWorkholding& sw = *setup.workholding;
    if (!pose.jaws || pose.outOfReach || !pose.refusal.empty() || !(sw.stopOffset < 0.0)) {
        return std::nullopt;
    }
    const JawPlacement& j = *pose.jaws;
    const Vec3 axis = j.axis.normalized();
    const Vec3 u = axis.unitOrthogonal();
    const Vec3 v = axis.cross(u);
    const Transform3 toTemplate = pose.templateToWcs.inverse();
    const StockProfile profile = stockProfile(doc, setup, toTemplate, j.heldEnd, axis, u, v);
    const double inner = j.outside ? 0.0 : 0.5 * j.gripDiameter;
    // Faces that touch the stock's side (the gripping faces) are not in its way, nor what touches
    // its held end. The stretch of the axis is halved to kFine, the depth to kDepthFine.
    constexpr double kClear = 0.05;
    constexpr double kEnd = 1e-6;
    constexpr double kFine = 1e-3;
    constexpr double kDepthFine = 1e-5;
    // The triangles of the parts that could be in its way somewhere along it, from the held end
    // as set.
    struct Candidate {
        std::vector<AxialPoint> points;
        double low = 0.0;
        double top = 0.0;
        std::size_t part = 0;
        bool stays = false; ///< Of the chuck's base: passed on the stock's way in.
    };
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < pose.parts.size(); ++i) {
        const PosedPart& part = pose.parts[i];
        if (!part.collides) {
            continue;
        }
        const std::shared_ptr<const geom3d::Mesh> mesh = partMesh(doc, part);
        if (!mesh) {
            continue;
        }
        const Transform3 xf = toTemplate * part.toWcs;
        for (const geom3d::Mesh::Triangle& t : mesh->triangles) {
            Candidate c{std::vector<AxialPoint>(3), std::numeric_limits<double>::infinity(),
                        -std::numeric_limits<double>::infinity(), i, part.member.empty()};
            double farthest = 0.0;
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec3 p = xf * mesh->vertices[t[k]] - j.heldEnd;
                c.points[k] = {p.dot(axis), Vec2(p.dot(u), p.dot(v))};
                c.low = std::min(c.low, c.points[k].h);
                c.top = std::max(c.top, c.points[k].h);
                farthest = std::max(farthest, c.points[k].q.norm());
            }
            if (c.top > kEnd && farthest > inner + kClear &&
                distanceFromAxis(c.points) < profile.largest() - kClear) {
                candidates.push_back(std::move(c));
            }
        }
    }
    // Whether the piece of `tri` from `lo` to `hi` along the stock is in its way, where it is or
    // anywhere the stock passed it on its way in: from `passed` nearer its held end on.
    const std::function<bool(const std::vector<AxialPoint>&, double, double, double)> inTheWay =
        [&](const std::vector<AxialPoint>& tri, double lo, double hi, double passed) {
            const double from = std::max(lo - passed, kEnd);
            const double to = std::min(hi, profile.length());
            if (from >= to) {
                return false;
            }
            const std::vector<AxialPoint> piece = clippedToBand(tri, lo, hi);
            if (piece.empty()) {
                return false;
            }
            double outmost = 0.0;
            for (const AxialPoint& p : piece) {
                outmost = std::max(outmost, p.q.norm());
            }
            if (outmost <= inner + kClear ||
                distanceFromAxis(piece) >= profile.outside(from, to) - kClear) {
                return false;
            }
            if (hi - lo <= kFine) {
                return true;
            }
            const double mid = 0.5 * (lo + hi);
            return inTheWay(tri, mid, hi, passed) || inTheWay(tri, lo, mid, passed);
        };
    // The part in the stock's way with its held end `depth` in past the stop (nullopt: none): of
    // the parts that stay put (`stays`), anywhere on its way in to there, else of the jaws, there.
    const double wanted = -sw.stopOffset;
    const double step = profile.bottom(1);
    const auto blockedAt = [&](double depth, bool stays) -> std::optional<std::size_t> {
        const double shift = wanted - depth; // the held end that much further out
        const double passed = stays ? depth : 0.0;
        for (const Candidate& c : candidates) {
            if (c.stays != stays) {
                continue;
            }
            const double low = c.low - shift;
            const double top = std::min(c.top - shift, profile.length() + passed);
            if (top <= kEnd || low - passed >= profile.length()) {
                continue;
            }
            std::vector<AxialPoint> tri = c.points;
            for (AxialPoint& p : tri) {
                p.h -= shift;
            }
            // Every slice it reaches, the one starting at its top too: a face square to the axis
            // on a slice's boundary is in that slice (the bands take their ends in).
            const std::size_t last = profile.sliceOf(top);
            for (std::size_t k = profile.sliceOf(std::max(low, 0.0)); k <= last; ++k) {
                if (inTheWay(tri, std::max(profile.bottom(k), kEnd), profile.bottom(k) + step,
                             passed)) {
                    return c.part;
                }
            }
        }
        return std::nullopt;
    };
    struct Limit {
        double clear = 0.0;
        std::size_t by = 0;
    };
    // How far in it goes clear of one kind of part, by halving from the stop to `wanted`.
    const auto limit = [&](bool stays) -> std::optional<Limit> {
        std::optional<std::size_t> by = blockedAt(wanted, stays);
        if (!by) {
            return std::nullopt;
        }
        double clear = 0.0;
        double blocked = wanted;
        if (const std::optional<std::size_t> atStop = blockedAt(0.0, stays)) {
            blocked = 0.0;
            by = atStop;
        }
        while (blocked - clear > kDepthFine) {
            const double mid = 0.5 * (clear + blocked);
            if (const std::optional<std::size_t> part = blockedAt(mid, stays)) {
                blocked = mid;
                by = part;
            } else {
                clear = mid;
            }
        }
        return Limit{clear, *by};
    };
    const std::optional<Limit> base = limit(true);
    const std::optional<Limit> jaws = limit(false);
    if (!base && !jaws) {
        return std::nullopt;
    }
    const Limit& first = !jaws || (base && base->clear <= jaws->clear) ? *base : *jaws;
    pose.parts[first.by].outOfReach = true;
    return WorkholdingReach{WorkholdingReach::Kind::Depth, wanted, 0.0, first.clear, {},
                            pose.parts[first.by].name};
}

std::optional<WorkholdingPose> posedForSetup(const Document& doc, const Setup& setup,
                                             bool onlyIfKept = false) {
    std::optional<WorkholdingPose> pose = posedAroundStock(doc, setup, onlyIfKept);
    if (!pose || !setup.workholding) {
        return pose;
    }
    if (auto inTheWay = stockInTheWay(doc, setup, *pose)) {
        pose->outOfReach = std::move(inTheWay);
    }
    // Where this setup's placement puts it: a chuck kept from the source setup may now be on a
    // rotary axis.
    const WorkholdingTemplate* w = doc.project().findWorkholding(setup.workholding->templateId);
    const StockHolding* held = !w ? nullptr
                               : setup.workholding->holding.empty()
                                   ? (w->holdings.empty() ? nullptr : &w->holdings.front())
                                   : w->findHolding(setup.workholding->holding);
    const machine::Machine* machine = findMachineFor(doc.project(), setup);
    if (w && machine && !machine->isLathe() && held && held->kind == HoldingKind::Chuck) {
        // A chuck on a rotary axis (DL-0100) that does not turn the stock about its own axis.
        const ChuckAxis axis = chuckAxis(*w, *held, pose->travel);
        if (const auto off = offRotaryAxis(doc, setup, *pose, *machine, axis.point, axis.direction);
            off && off->first >= 0.01) {
            pose->warnings.push_back(fmt::format(
                "the axis of '{}' is {:.3f} mm off the {} axis that turns it, so the stock does "
                "not turn about its own axis: centre the stock on the {} axis, or place the "
                "setup's work on the machine by its workholding",
                w->name, off->first, off->second, off->second));
        }
    }
    if (w && machine && !machine->isLathe() && held && held->kind == HoldingKind::Dovetail &&
        pose->held && w->up.norm() > 1e-9) {
        // A dovetail on a rotary axis (DL-0127): what counts is the stock's middle on the axis
        // that turns it, whether or not that is the fixture's centre.
        if (const auto off =
                offRotaryAxis(doc, setup, *pose, *machine, *pose->held, w->up.normalized())) {
            std::erase(pose->warnings, pose->offCentre);
            pose->offCentre.clear();
            if (off->first > kOffCentreTolerance) {
                pose->offCentre =
                    fmt::format("the stock's middle is {:.3f} mm off the {} axis that turns it",
                                off->first, off->second);
                pose->warnings.push_back(pose->offCentre);
            }
        }
    }
    return pose;
}

} // namespace

bool onRotaryMount(const Project& project, const Setup& setup) {
    const machine::Machine* machine = findMachineFor(project, setup);
    if (!setup.workholding || !machine || machine->isLathe()) {
        return false;
    }
    const auto line = machine::rotaryLineOf(machine::effectiveModel(*machine),
                                            placementOf(setup, *machine).carrier);
    if (!line) {
        return false;
    }
    // The work's turn onto the machine only: where its mount point is does not matter.
    const Vec3 up = workMount(setup, *machine).wcs.linear() *
                    (stockFrameInWcs(setup).linear() * setup.workholding->up.normalized());
    return std::abs(std::abs(up.normalized().dot(line->direction.normalized())) - 1.0) < 1e-6;
}

std::optional<WorkholdingPose> setupWorkholdingPose(const Document& doc, const Setup& setup) {
    auto pose = posedForSetup(doc, setup);
    if (pose && pose->outOfReach) {
        throw userError(reachMessage(*pose->outOfReach, doc.project().displayUnit));
    }
    if (pose && !pose->refusal.empty()) {
        throw userError(pose->refusal);
    }
    return pose;
}

std::optional<WorkholdingPose> shownWorkholdingPose(const Document& doc, const Setup& setup,
                                                    bool onlyIfKept) {
    return posedForSetup(doc, setup, onlyIfKept);
}

bool closesOnCarriedStock(const Project& project, const Setup& setup) {
    if (const Setup* source = workholdingSource(project, setup)) {
        return closesOnCarriedStock(project, *source);
    }
    if (setup.stock.kind != StockKind::FromSetup || !setup.workholding) {
        return false;
    }
    const SetupWorkholding& sw = *setup.workholding;
    const machine::Machine* machine = findMachineFor(project, setup);
    const WorkholdingTemplate* w = project.findWorkholding(sw.templateId);
    const StockHolding* held = w ? holdingUsed(*w, sw) : nullptr;
    const bool ownJaws = sw.cutsJaws || (sw.softJaws && sw.softJaws->model);
    return machine && !machine->isLathe() && held && held->kind == HoldingKind::Jaws && !ownJaws;
}

namespace {

std::optional<StockLeft> stockLeftToShow(const Document& doc, const Setup& setup,
                                         CancelToken* cancel) {
    if (!closesOnCarriedStock(doc.project(), setup)) {
        return std::nullopt;
    }
    const Setup* vise = &setup;
    while (const Setup* source = workholdingSource(doc.project(), *vise)) {
        vise = source;
    }
    StockLeft out;
    out.toProject = posingFrame(*vise);
    const auto left = stockLeftByEarlierSetups(doc, setup, out.toProject, cancel);
    if (!left) {
        return std::nullopt;
    }
    out.stock = std::shared_ptr<const sim::Stock>(left, &left->stock);
    return out;
}

} // namespace

std::optional<StockLeft> shownStockLeft(const Document& doc, const Setup& setup, bool onlyIfKept) {
    CancelToken never;
    return stockLeftToShow(doc, setup, onlyIfKept ? nullptr : &never);
}

void workOutCarriedStock(const Document& doc, const Setup& setup, CancelToken& cancel) {
    if (!closesOnCarriedStock(doc.project(), setup)) {
        return;
    }
    (void)stockLeftToShow(doc, setup, &cancel);
    if (const Setup* source = workholdingSource(doc.project(), setup)) {
        workOutCarriedStock(doc, *source, cancel);
    }
}

bool waitsForCarriedStock(const Document& doc, const Setup& setup) {
    if (const Setup* source = workholdingSource(doc.project(), setup)) {
        return waitsForCarriedStock(doc, *source) ||
               (closesOnCarriedStock(doc.project(), setup) && !shownStockLeft(doc, setup, true));
    }
    return closesOnCarriedStock(doc.project(), setup) &&
           !stockSources(doc.project(), setup).empty() &&
           !stockLeftByEarlierSetups(doc, setup, posingFrame(setup), nullptr);
}

bool jawSetFits(const WorkholdingTemplate& chuck, const WorkholdingTemplate& jawSet) {
    return chuck.jawMount && jawSet.jawSet &&
           machine::sameMountName(chuck.jawMount->interfaceName, jawSet.jawSet->interfaceName);
}

const cad::Model* posedPartModel(const Document& doc, const PosedPart& part) {
    if (part.box) {
        // Made once per size.
        static std::mutex boxLock;
        static std::map<std::string, std::unique_ptr<const cad::Model>> boxes;
        const std::string size =
            fmt::format("{:.9g},{:.9g},{:.9g}", part.box->x(), part.box->y(), part.box->z());
        const std::lock_guard<std::mutex> guard(boxLock);
        auto& model = boxes[size];
        if (!model) {
            model = std::make_unique<const cad::Model>(cad::boxSolid(Vec3::Zero(), *part.box));
        }
        return model.get();
    }
    const cad::Model* model = doc.modelData(part.sha256);
    if (model && part.withoutSolid > 0) {
        // Made once per file and jaw.
        static std::mutex bodyLock;
        static std::map<std::pair<std::string, int>, std::unique_ptr<const cad::Model>> bodies;
        const std::lock_guard<std::mutex> guard(bodyLock);
        auto& body = bodies[{part.sha256, part.withoutSolid}];
        if (!body) {
            body = std::make_unique<const cad::Model>(cad::withoutSolid(*model, part.withoutSolid));
        }
        return body.get();
    }
    if (model && part.jawSide != 0) {
        // Made once per model read and jaw: its faces are found in the model by what they are, and
        // the same file read again (a project opened again) has others. The model is kept with
        // them, so that its address stays its own, until no document has it any more.
        struct Jaws {
            cad::Model of;
            std::array<std::unique_ptr<const cad::Model>, 2> jaw;
        };
        static std::mutex jawLock;
        static std::map<const void*, Jaws> made;
        const std::lock_guard<std::mutex> guard(jawLock);
        std::erase_if(made, [](const auto& entry) { return !entry.second.of.isShared(); });
        const auto [it, added] = made.try_emplace(&model->impl());
        if (added) {
            it->second.of = *model;
        }
        auto& jaw = it->second.jaw[part.jawSide < 0 ? 0 : 1];
        if (!jaw) {
            std::vector<cad::Model> solids = cad::solidsOf(*model);
            std::erase_if(solids, [&](const cad::Model& s) {
                return s.info().bounds.center().x() * part.jawSide < 0.0;
            });
            jaw = std::make_unique<const cad::Model>(cad::compound(solids));
        }
        return jaw.get();
    }
    if (!model || !part.cut) {
        return model;
    }
    // Made once per jaw and cut: the same cut on the same file is the same solid.
    static std::mutex lock;
    static std::map<std::string, std::unique_ptr<const cad::Model>> made;
    const JawCut& c = *part.cut;
    const std::string key =
        fmt::format("{}|{:.9g},{:.9g},{:.9g}|{:.9g},{:.9g},{:.9g}|{:.9g}|{:.9g}|{}", part.sha256,
                    c.axisPoint.x(), c.axisPoint.y(), c.axisPoint.z(), c.axisDirection.x(),
                    c.axisDirection.y(), c.axisDirection.z(), c.radius, c.from, c.bore);
    const std::lock_guard<std::mutex> guard(lock);
    if (const auto it = made.find(key); it != made.end()) {
        return it->second.get();
    }
    // The removed volume about Z, then onto the cut's axis.
    constexpr double kFar = 1.0e4;
    const std::vector<Vec2> profile =
        c.bore
            ? std::vector<Vec2>{{c.from, 0.0}, {kFar, 0.0}, {kFar, c.radius}, {c.from, c.radius}}
            : std::vector<Vec2>{{c.from, c.radius}, {kFar, c.radius}, {kFar, kFar}, {c.from, kFar}};
    const Vec3 z = c.axisDirection.normalized();
    const Vec3 x = (std::abs(z.x()) < 0.9 ? Vec3(Vec3::UnitX()) : Vec3(Vec3::UnitY()))
                       .cross(z)
                       .normalized()
                       .cross(z)
                       .normalized();
    Transform3 onAxis = Transform3::Identity();
    onAxis.linear() << x, z.cross(x), z;
    onAxis.translation() = c.axisPoint;
    const cad::Model removed = cad::transformed(cad::revolvedAboutZ(profile), onAxis);
    auto cut = std::make_unique<const cad::Model>(cad::subtracted(*model, removed));
    return made.emplace(key, std::move(cut)).first->second.get();
}

void removeUnusedWorkholdings(Project& project) {
    std::erase_if(project.workholdings, [&](const WorkholdingTemplate& w) {
        return std::none_of(project.setups.begin(), project.setups.end(), [&](const Setup& s) {
            return s.workholding &&
                   (s.workholding->templateId == w.id || s.workholding->jawSet == w.id);
        });
    });
}

void useWorkholdingTemplate(Project& project, const WorkholdingTemplate& w, const Uuid& setupId) {
    auto it = std::find_if(project.workholdings.begin(), project.workholdings.end(),
                           [&](const WorkholdingTemplate& t) { return t.id == w.id; });
    if (it != project.workholdings.end()) {
        *it = w;
    } else {
        project.workholdings.push_back(w);
    }
    Setup& s = *project.findSetup(setupId);
    SetupWorkholding placement = s.workholding.value_or(SetupWorkholding{});
    if (w.jawSet) {
        if (placement.jawSet != w.id) {
            placement.jawOption.clear(); // another set's ways and steps are its own
            placement.step.clear();
        }
        placement.jawSet = w.id; // on the setup's chuck (DL-0069)
    } else {
        placement.templateId = w.id;
        startParallels(project, s.workholding ? &*s.workholding : nullptr, placement);
        startSoftJaws(s.workholding ? &*s.workholding : nullptr, placement);
    }
    s.workholding = placement;
    removeUnusedWorkholdings(project);
}

} // namespace ocam::document
