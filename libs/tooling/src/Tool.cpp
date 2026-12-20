// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/tooling/Tool.hpp"

#include "ocam/tooling/TurningHolder.hpp"

#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace ocam::tooling {
namespace {

struct TypeInfo {
    ToolType type;
    std::string_view id;
    std::string_view display;
};

constexpr std::array<TypeInfo, 23> kTypes{{
    {ToolType::FlatEndMill, "flat_end_mill", "Flat end mill"},
    {ToolType::BallEndMill, "ball_end_mill", "Ball end mill"},
    {ToolType::BullNoseEndMill, "bull_nose_end_mill", "Bull-nose end mill"},
    {ToolType::FaceMill, "face_mill", "Face mill"},
    {ToolType::Chamfer, "chamfer_mill", "Chamfer mill"},
    {ToolType::Engraver, "engraver", "Engraver"},
    {ToolType::Drill, "drill", "Drill"},
    {ToolType::SpotDrill, "spot_drill", "Spot drill"},
    {ToolType::CenterDrill, "center_drill", "Center drill"},
    {ToolType::Reamer, "reamer", "Reamer"},
    {ToolType::BoringBar, "boring_bar", "Boring bar"},
    {ToolType::Tap, "tap", "Tap"},
    {ToolType::ThreadMill, "thread_mill", "Thread mill"},
    {ToolType::SlotCutter, "slot_cutter", "Slot cutter"},
    {ToolType::Dovetail, "dovetail_cutter", "Dovetail cutter"},
    {ToolType::Lollipop, "lollipop", "Lollipop cutter"},
    {ToolType::Form, "form", "Form tool"},
    {ToolType::Probe, "probe", "Probe"},
    {ToolType::TurningInsert, "turning_insert", "Turning insert"},
    {ToolType::GroovingInsert, "grooving_insert", "Grooving insert"},
    {ToolType::ThreadingInsert, "threading_insert", "Threading insert"},
    {ToolType::PartingInsert, "parting_insert", "Parting insert"},
    {ToolType::BarPuller, "bar_puller", "Bar puller"},
}};

struct CoolantName {
    Coolant coolant;
    std::string_view id;
    std::string_view display;
};
// The stored names of the first five are those of files from before DL-0116.
constexpr std::array<CoolantName, 8> kCoolants{{
    {Coolant::Off, "off", "Off"},
    {Coolant::Flood, "flood", "Flood"},
    {Coolant::Mist, "mist", "Mist"},
    {Coolant::Air, "air", "Air blast"},
    {Coolant::ThroughTool, "through_tool", "Through spindle"},
    {Coolant::AirThroughSpindle, "air_through_spindle", "Air through spindle"},
    {Coolant::Mql, "mql", "MQL"},
    {Coolant::Vacuum, "vacuum", "Vacuum"},
}};

bool isDrill(ToolType t) {
    return t == ToolType::Drill || t == ToolType::SpotDrill;
}

bool hasPointAngle(ToolType t) {
    return t == ToolType::Drill || t == ToolType::SpotDrill || t == ToolType::CenterDrill ||
           t == ToolType::Chamfer || t == ToolType::Engraver;
}

} // namespace

std::string_view toString(ToolType type) noexcept {
    for (const auto& t : kTypes) {
        if (t.type == type) {
            return t.id;
        }
    }
    return "unknown";
}

std::optional<ToolType> parseToolType(std::string_view text) noexcept {
    for (const auto& t : kTypes) {
        if (t.id == text) {
            return t.type;
        }
    }
    return std::nullopt;
}

std::string_view displayName(ToolType type) noexcept {
    for (const auto& t : kTypes) {
        if (t.type == type) {
            return t.display;
        }
    }
    return "Unknown";
}

bool isTurningTool(ToolType type) noexcept {
    return type == ToolType::TurningInsert || type == ToolType::GroovingInsert ||
           type == ToolType::ThreadingInsert || type == ToolType::PartingInsert;
}

bool liveIsChosen(ToolType type) noexcept {
    return type == ToolType::Drill || type == ToolType::SpotDrill ||
           type == ToolType::CenterDrill || type == ToolType::Reamer ||
           type == ToolType::BoringBar || type == ToolType::Tap;
}

bool isLive(const Tool& tool) noexcept {
    if (liveIsChosen(tool.type)) {
        return tool.live;
    }
    return !isTurningTool(tool.type) && tool.type != ToolType::BarPuller &&
           tool.type != ToolType::Probe;
}

const std::vector<ToolType>& allToolTypes() {
    static const std::vector<ToolType> types = [] {
        std::vector<ToolType> v;
        for (const auto& t : kTypes) {
            v.push_back(t.type);
        }
        return v;
    }();
    return types;
}

ToolFamily toolFamily(ToolType type) noexcept {
    switch (type) {
    case ToolType::Drill:
    case ToolType::SpotDrill:
    case ToolType::CenterDrill:
    case ToolType::Reamer:
    case ToolType::BoringBar:
    case ToolType::Tap:
        return ToolFamily::HoleMaking;
    case ToolType::Probe:
        return ToolFamily::Probing;
    case ToolType::BarPuller: // a lathe's tool, listed with them
        return ToolFamily::Turning;
    default:
        return isTurningTool(type) ? ToolFamily::Turning : ToolFamily::Milling;
    }
}

std::vector<ToolType> toolTypesOf(ToolFamily family) {
    std::vector<ToolType> out;
    for (ToolType t : allToolTypes()) {
        if (toolFamily(t) == family) {
            out.push_back(t);
        }
    }
    return out;
}

std::string_view toString(HolderKind kind) noexcept {
    return kind == HolderKind::Turning ? "turning" : "milling";
}

std::optional<HolderKind> parseHolderKind(std::string_view text) noexcept {
    if (text == "milling") {
        return HolderKind::Milling;
    }
    if (text == "turning") {
        return HolderKind::Turning;
    }
    return std::nullopt;
}

HolderKind holderKindFor(ToolType type) noexcept {
    return isTurningTool(type) ? HolderKind::Turning : HolderKind::Milling;
}

std::string_view toString(InsertLocking locking) noexcept {
    switch (locking) {
    case InsertLocking::CylindricalHole:
        return "cylindrical_hole";
    case InsertLocking::NoHole:
        return "no_hole";
    case InsertLocking::CountersunkHole:
        return "countersunk_hole";
    case InsertLocking::NotSet:
        break;
    }
    return "not_set";
}

std::optional<InsertLocking> parseInsertLocking(std::string_view text) noexcept {
    for (const InsertLocking l : {InsertLocking::NotSet, InsertLocking::CylindricalHole,
                                  InsertLocking::NoHole, InsertLocking::CountersunkHole}) {
        if (toString(l) == text) {
            return l;
        }
    }
    return std::nullopt;
}

std::string_view toString(Coolant c) noexcept {
    for (const CoolantName& n : kCoolants) {
        if (n.coolant == c) {
            return n.id;
        }
    }
    return "off";
}

std::optional<Coolant> parseCoolant(std::string_view text) noexcept {
    for (const CoolantName& n : kCoolants) {
        if (n.id == text) {
            return n.coolant;
        }
    }
    return std::nullopt;
}

std::string_view displayName(Coolant c) noexcept {
    for (const CoolantName& n : kCoolants) {
        if (n.coolant == c) {
            return n.display;
        }
    }
    return "Off";
}

const std::vector<Coolant>& basicCoolants() {
    // Flood first and extraction last; through the spindle after what flows around the tool
    // (DL-0116).
    static const std::vector<Coolant> all{Coolant::Flood,
                                          Coolant::Mist,
                                          Coolant::Air,
                                          Coolant::ThroughTool,
                                          Coolant::AirThroughSpindle,
                                          Coolant::Mql,
                                          Coolant::Vacuum};
    return all;
}

int CoolantSet::size() const noexcept {
    int n = 0;
    for (unsigned b = bits_; b != 0; b &= b - 1) {
        ++n;
    }
    return n;
}

std::vector<Coolant> CoolantSet::members() const {
    std::vector<Coolant> out;
    for (const Coolant c : basicCoolants()) {
        if (contains(c)) {
            out.push_back(c);
        }
    }
    return out;
}

std::string toString(CoolantSet c) {
    if (c.off()) {
        return "off";
    }
    std::string out;
    for (const Coolant m : c.members()) {
        if (!out.empty()) {
            out += '+';
        }
        out += toString(m);
    }
    return out;
}

std::optional<CoolantSet> parseCoolantSet(std::string_view text) {
    CoolantSet set;
    bool sawOff = false;
    int names = 0;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t plus = std::min(text.find('+', start), text.size());
        std::string_view name = text.substr(start, plus - start);
        while (!name.empty() && name.front() == ' ') {
            name.remove_prefix(1);
        }
        while (!name.empty() && name.back() == ' ') {
            name.remove_suffix(1);
        }
        const auto c = parseCoolant(name);
        if (!c) {
            return std::nullopt;
        }
        sawOff = sawOff || *c == Coolant::Off;
        set.insert(*c);
        ++names;
        start = plus + 1;
    }
    if (sawOff && names > 1) {
        return std::nullopt;
    }
    return set;
}

std::string displayName(CoolantSet c) {
    if (c.off()) {
        return std::string(displayName(Coolant::Off));
    }
    std::string out;
    for (const Coolant m : c.members()) {
        if (!out.empty()) {
            out += " + ";
        }
        out += displayName(m);
    }
    return out;
}

double CuttingPreset::spindleSpeed(double toolDiameter) const noexcept {
    return toolDiameter > 0.0 ? surfaceSpeed / (kPi * toolDiameter) : 0.0;
}

double CuttingPreset::feedRate(double toolDiameter, int flutes) const noexcept {
    return feedPerTooth * std::max(flutes, 0) * spindleSpeed(toolDiameter);
}

const CuttingPreset* Tool::findPreset(const Uuid& presetId) const {
    auto it = std::find_if(presets.begin(), presets.end(),
                           [&](const CuttingPreset& p) { return p.id == presetId; });
    return it == presets.end() ? nullptr : &*it;
}

std::vector<std::string> Tool::validate() const {
    std::vector<std::string> issues;
    auto require = [&](bool ok, std::string message) {
        if (!ok) {
            issues.push_back(std::move(message));
        }
    };

    require(stickout >= 0.0, "stickout must not be negative");
    if (solid) {
        require(type == ToolType::TurningInsert || type == ToolType::GroovingInsert ||
                    type == ToolType::ThreadingInsert,
                "only turning, grooving and threading tools can be solid bars");
        require(!holderId, "a solid bar is one piece: it has no holder");
        require(solid->minBore > 0.0, "a solid bar needs its minimum bore");
        require(solid->shankDiameter > 0.0, "a solid bar needs its shank diameter");
        require(solid->headLength > 0.0, "a solid bar needs its head length");
        require(solid->overallLength >= solid->headLength,
                "a solid bar's overall length must not be below its head length");
        require(solid->maxOverhang >= 0.0 && solid->maxDepth >= 0.0,
                "a solid bar's overhang and depth must not be negative");
        require(solid->centreToTip > 0.0 && solid->centreToTip < solid->minBore,
                "a solid bar's centre to tip must be between 0 and its minimum bore");
    }

    for (const auto& p : presets) {
        const std::string label =
            p.name.empty() ? std::string("unnamed preset") : "preset '" + p.name + "'";
        require(p.surfaceSpeed >= 0.0 && p.feedPerTooth >= 0.0 && p.axialDepth >= 0.0 &&
                    p.radialDepth >= 0.0,
                label + ": speeds, feeds and depths must not be negative");
        require(p.plungeFeed >= 0.0 && p.rampFeed >= 0.0 && p.leadFeed >= 0.0 && p.linkFeed >= 0.0,
                label + ": plunge, ramp, lead and link feeds must not be negative");
        require(p.partOffEndFeed >= 0.0, label + ": the part-off end feed must not be negative");
        require(p.leadFeedPerRev >= 0.0, label + ": the lead feed must not be negative");
        require(p.pullFeed >= 0.0, label + ": the pull feed must not be negative");
        require(p.rampAngle >= 0.0 && p.rampAngle <= kPi / 2.0,
                label + ": ramp angle must be between 0 and 90 degrees");
    }

    if (isTurningTool(type)) {
        const TurningInsert& in = insert;
        const bool widthBased = type == ToolType::GroovingInsert || type == ToolType::PartingInsert;
        if (widthBased) {
            require(in.width > 0.0, "insert width must be positive");
        } else {
            require(in.inscribedCircle > 0.0, "inscribed circle must be positive");
        }
        require(in.noseRadius >= 0.0, "nose radius must not be negative");
        require(in.orientation >= 1 && in.orientation <= 9, "orientation must be 1-9");
        require(in.hand == "L" || in.hand == "R" || in.hand == "N", "hand must be L, R or N");
        if (type == ToolType::TurningInsert) {
            try {
                (void)turningShape(*this);
            } catch (const Error& e) {
                issues.emplace_back(e.what());
            }
        }
        if (type == ToolType::ThreadingInsert) {
            require(in.threadPitch > 0.0, "thread pitch must be positive");
        }
        return issues;
    }

    const MillGeometry& g = mill;
    const double r = g.diameter / 2.0;
    require(g.diameter > 0.0, "diameter must be positive");
    require(g.overallLength > 0.0, "overall length must be positive");
    require(g.fluteLength > 0.0, "flute length must be positive");
    require(g.fluteLength <= g.overallLength, "flute length must not exceed overall length");
    require(g.flutes >= 1, "a tool needs at least one flute");
    require(g.shankDiameter >= 0.0, "shank diameter must not be negative");
    require(stickout <= g.overallLength || stickout == 0.0, "stickout exceeds overall length");
    if (!issues.empty()) {
        return issues; // later checks assume basic sizes are valid
    }

    if (isDrill(type)) {
        // 180 degrees is a flat-bottom drill, such as an indexable drill.
        require(g.tipAngle > 0.0 && g.tipAngle <= kPi,
                "point angle must be greater than 0 and at most 180 degrees");
    } else if (hasPointAngle(type)) {
        require(g.tipAngle > 0.0 && g.tipAngle < kPi,
                "point angle must be greater than 0 and less than 180 degrees");
    }

    constexpr double kSteepest = 89.0 * kPi / 180.0; // an edge angle from the axis
    switch (type) {
    case ToolType::FlatEndMill:
        require(g.cornerChamfer >= 0.0 && g.cornerChamfer < r,
                "corner chamfer must not be negative and must be smaller than the radius");
        require(g.fluteLength >= g.cornerChamfer, "flute length must cover the corner chamfer");
        break;
    case ToolType::FaceMill: {
        const bool angle = g.taperAngle >= 0.0 && g.taperAngle <= kSteepest;
        const bool corner = g.cornerRadius >= 0.0 && g.cornerRadius < r;
        require(angle, "lead angle must be from 0 to 89 degrees");
        require(corner, "corner radius must not be negative and must be smaller than the radius");
        if (angle && corner) {
            const double turn = kPi / 2.0 - g.taperAngle;
            require(g.fluteLength >=
                        g.cornerRadius * std::tan(turn / 2.0) * std::cos(g.taperAngle) - 1e-9,
                    "edge height must cover the corner radius");
        }
        require(g.bodyLength == 0.0 ||
                    (g.bodyLength >= g.fluteLength && g.bodyLength <= g.overallLength),
                "body height must reach the top of the edge and not exceed the overall length");
        break;
    }
    case ToolType::Dovetail: {
        const bool angle = g.taperAngle > 0.0 && g.taperAngle <= kSteepest;
        const bool corner = g.cornerRadius >= 0.0 && g.cornerRadius < r;
        require(angle, "dovetail angle must be at least 1 and less than 90 degrees");
        require(corner, "corner radius must not be negative and must be smaller than the radius");
        if (angle && corner) {
            const bool covers =
                g.fluteLength >= g.cornerRadius * (1.0 + std::sin(g.taperAngle)) - 1e-9;
            require(covers, "cutting height must cover the corner radius");
            if (covers) {
                require(
                    dovetailTopRadius(g) > 0.0,
                    "the dovetail angle and cutting height leave nothing of the cutter at its top");
                require(g.neckDiameter <= 0.0 ||
                            g.neckDiameter / 2.0 <= dovetailTopRadius(g) + 1e-9,
                        "neck diameter must not exceed the cutter's diameter at its top");
            }
        }
        break;
    }
    case ToolType::BallEndMill:
        // An indexable ball mill's flutes may end below the ball's equator: the profile draws
        // the whole ball, and the flute length is how deep it cuts (DL-0112).
        require(g.overallLength >= r, "overall length must reach the top of the ball");
        break;
    case ToolType::BullNoseEndMill:
        // A high-feed mill's corner radius is often larger than its flute length (DL-0112).
        require(g.cornerRadius > 0.0 && g.cornerRadius < r,
                "corner radius must be positive and smaller than the radius");
        require(g.overallLength >= g.cornerRadius,
                "overall length must reach the top of the corner radius");
        break;
    case ToolType::Drill:
    case ToolType::SpotDrill:
        require(g.fluteLength >= drillPointLength(*this),
                "flute length must cover the drill point");
        break;
    case ToolType::Chamfer:
    case ToolType::Engraver:
        require(g.tipDiameter >= 0.0 && g.tipDiameter < g.diameter,
                "tip diameter must be smaller than the diameter");
        break;
    case ToolType::CenterDrill:
        require(g.tipDiameter > 0.0 && g.tipDiameter < g.diameter,
                "pilot diameter must be positive and smaller than the body diameter");
        require(g.tipLength > 0.0, "pilot length must be positive");
        break;
    case ToolType::Tap:
        require(g.threadPitch > 0.0, "thread pitch must be positive");
        break;
    case ToolType::ThreadMill:
        if (g.singlePoint) {
            require(g.minPitch > 0.0 && g.maxPitch >= g.minPitch,
                    "a single-point thread mill's pitch range must be positive, its coarsest "
                    "pitch not finer than its finest");
        } else {
            require(g.threadPitch > 0.0, "thread pitch must be positive");
        }
        break;
    case ToolType::SlotCutter:
        require(g.neckDiameter > 0.0 && g.neckDiameter < g.diameter,
                "neck diameter must be positive and smaller than the cutter diameter");
        require(g.neckLength > g.fluteLength, "neck must extend above the cutting width");
        break;
    case ToolType::Lollipop:
        require(g.neckDiameter > 0.0 && g.neckDiameter < g.diameter,
                "neck diameter must be positive and smaller than the ball diameter");
        require(g.neckLength > g.diameter, "neck must extend above the ball");
        break;
    case ToolType::Probe:
        require(g.neckDiameter > 0.0 && g.neckDiameter <= g.diameter,
                "stylus stem diameter must be positive and not larger than the ball");
        require(g.fluteLength >= g.diameter, "the stylus must be longer than its ball");
        require(g.triggerOffset >= 0.0 && g.triggerOffset < r / 2.0,
                "trigger offset must not be negative and less than a quarter of the ball "
                "diameter");
        break;
    case ToolType::BarPuller:
        require(g.tipDiameter > 0.0 && g.tipDiameter < g.diameter,
                "the largest bar a puller grips must be positive and smaller than its body");
        break;
    case ToolType::Form:
        require(g.formProfile.size() >= 2, "form profile needs at least two points");
        if (!g.formProfile.empty()) {
            require(g.formProfile.front().x() == 0.0, "form profile must start on the axis");
            require(std::all_of(g.formProfile.begin(), g.formProfile.end(),
                                [](const Vec2& p) { return p.x() >= 0.0 && p.y() >= 0.0; }),
                    "form profile points must have non-negative radius and height");
        }
        break;
    default:
        break;
    }

    if (g.neckDiameter > 0.0 && type != ToolType::SlotCutter && type != ToolType::Lollipop &&
        type != ToolType::Probe) {
        require(g.neckDiameter <= g.diameter, "neck diameter must not exceed the diameter");
        require(g.neckLength >= g.fluteLength, "neck must start above the flutes");
    }
    if (type == ToolType::BoringBar && g.tipAngle > 0.0) {
        // A back-chamfer cutter's cone runs from its head up to its neck.
        require(g.tipAngle < kPi, "point angle must be below 180 degrees");
        require(g.neckDiameter > 0.0 && g.neckDiameter < g.diameter,
                "a boring bar with a point angle (a back-chamfer cutter) needs a neck narrower "
                "than its head");
        if (g.neckDiameter > 0.0 && g.neckDiameter < g.diameter && g.tipAngle < kPi) {
            require(g.neckLength >= g.fluteLength + (g.diameter - g.neckDiameter) / 2.0 /
                                                        std::tan(g.tipAngle / 2.0),
                    "the neck must start above the back-chamfer cutter's cone");
        }
    }
    return issues;
}

std::vector<std::string> Holder::validate() const {
    std::vector<std::string> issues;
    const auto& v = profile.vertices();
    if (v.size() < 2) {
        issues.emplace_back("holder profile needs at least two points");
        return issues;
    }
    if (profile.isClosed()) {
        issues.emplace_back("holder profile must be an open polyline");
    }
    if (std::any_of(v.begin(), v.end(), [](const geom2d::Vertex& p) { return p.p.x() < 0.0; })) {
        issues.emplace_back("holder profile radius must not be negative");
    }
    if (v.front().p.x() != 0.0 || v.back().p.x() != 0.0) {
        issues.emplace_back("holder profile must start and end on the axis");
    }
    if (length() <= 0.0 || maxRadius() <= 0.0) {
        issues.emplace_back("holder profile needs a positive length and radius");
    }
    if (gaugeLine) {
        double lo = v.front().p.y();
        double hi = lo;
        for (const auto& p : v) {
            lo = std::min(lo, p.p.y());
            hi = std::max(hi, p.p.y());
        }
        if (!std::isfinite(*gaugeLine) || *gaugeLine <= lo || *gaugeLine > hi) {
            issues.emplace_back("the gauge line must be within the outline's height");
        }
    }
    if (iso) {
        for (std::string& issue : tooling::validate(*iso)) {
            issues.push_back(std::move(issue));
        }
    }
    return issues;
}

bool holds(const Holder& holder, ToolType type) noexcept {
    return holder.kind == holderKindFor(type) && (!holder.iso || type == ToolType::TurningInsert);
}

bool isSinglePointThreadMill(const Tool& tool) noexcept {
    return tool.type == ToolType::ThreadMill && tool.mill.singlePoint;
}

double madePitch(const Tool& tool) noexcept {
    const bool made =
        tool.type == ToolType::Tap || (tool.type == ToolType::ThreadMill && !tool.mill.singlePoint);
    return made ? tool.mill.threadPitch : 0.0;
}

bool pitchInRange(const Tool& tool, double pitch) noexcept {
    constexpr double kMicrometre = 1e-3;
    return pitch >= tool.mill.minPitch - kMicrometre && pitch <= tool.mill.maxPitch + kMicrometre;
}

double visibleLength(const Tool& tool) noexcept {
    return tool.stickout > 0.0 ? tool.stickout : tool.mill.overallLength;
}

double gaugeLength(const Tool& tool, const Holder* holder) noexcept {
    return visibleLength(tool) + (holder ? holder->gaugeHeight() : 0.0);
}

double drillPointLength(const Tool& tool) noexcept {
    const double a = tool.mill.tipAngle;
    if (!isDrill(tool.type) || a <= 0.0 || a >= kPi) {
        return 0.0;
    }
    return tool.mill.diameter / 2.0 / std::tan(a / 2.0);
}

double stickoutForGauge(double gauge, const Holder* holder) noexcept {
    return gauge - (holder ? holder->gaugeHeight() : 0.0);
}

double Holder::maxRadius() const {
    double r = 0.0;
    for (const Vec2& p : profile.discretize(0.01)) {
        r = std::max(r, p.x());
    }
    return r;
}

double Holder::length() const {
    const auto& v = profile.vertices();
    if (v.empty()) {
        return 0.0;
    }
    double lo = v.front().p.y();
    double hi = lo;
    for (const auto& p : v) {
        lo = std::min(lo, p.p.y());
        hi = std::max(hi, p.p.y());
    }
    return hi - lo;
}

double Holder::gaugeHeight() const {
    if (gaugeLine) {
        return *gaugeLine;
    }
    double top = 0.0;
    for (const auto& v : profile.vertices()) {
        top = std::max(top, v.p.y());
    }
    return top;
}

std::vector<Vec2> Holder::outsideSpindle(double tolerance) const {
    std::vector<Vec2> pts = profile.discretize(tolerance);
    if (!gaugeLine || pts.empty()) {
        return pts;
    }
    // Clipped to heights up to the gauge line: where the outline crosses it, the crossing.
    const double g = *gaugeLine;
    std::vector<Vec2> out;
    const auto add = [&](const Vec2& p) {
        if (out.empty() || (out.back() - p).norm() > 1e-12) {
            out.push_back(p);
        }
    };
    for (std::size_t k = 0; k < pts.size(); ++k) {
        if (k > 0 && (pts[k - 1].y() <= g) != (pts[k].y() <= g)) {
            const Vec2& a = pts[k - 1];
            const Vec2& b = pts[k];
            const double t = (g - a.y()) / (b.y() - a.y());
            add({a.x() + t * (b.x() - a.x()), g});
        }
        if (pts[k].y() <= g) {
            add(pts[k]);
        }
    }
    if (!out.empty() && out.back().x() != 0.0) {
        add({0.0, out.back().y()});
    }
    return out;
}

Holder makeHolder(std::string name, const HolderDimensions& d) {
    std::vector<Vec2> pts{{0.0, 0.0}};
    double h = 0.0;
    auto step = [&](double bottomDiameter, double topDiameter, double length) {
        if (bottomDiameter <= 0.0 || topDiameter <= 0.0 || length <= 0.0) {
            return;
        }
        pts.emplace_back(bottomDiameter / 2.0, h);
        h += length;
        pts.emplace_back(topDiameter / 2.0, h);
    };
    step(d.noseDiameter, d.noseTopDiameter > 0.0 ? d.noseTopDiameter : d.noseDiameter,
         d.noseLength);
    step(d.bodyDiameter, d.bodyDiameter, d.bodyLength);
    step(d.flangeDiameter, d.flangeDiameter, d.flangeLength);
    if (h <= 0.0) {
        throw Error(ErrorCode::InvalidArgument, "a holder needs a step with a diameter and length");
    }
    pts.emplace_back(0.0, h);
    Holder holder;
    holder.name = std::move(name);
    holder.profile = geom2d::Polyline::fromPoints(pts, false);
    return holder;
}

Tool makeFlatEndMill(int number, double diameter, double fluteLength, double overallLength) {
    Tool t;
    t.number = number;
    t.type = ToolType::FlatEndMill;
    t.name = fmt::format("Ø{:g} flat end mill", diameter);
    t.mill.diameter = diameter;
    t.mill.fluteLength = fluteLength;
    t.mill.overallLength = overallLength;
    t.mill.flutes = 3;
    return t;
}

Tool makeBallEndMill(int number, double diameter, double fluteLength, double overallLength) {
    Tool t = makeFlatEndMill(number, diameter, fluteLength, overallLength);
    t.type = ToolType::BallEndMill;
    t.name = fmt::format("Ø{:g} ball end mill", diameter);
    t.mill.flutes = 2;
    return t;
}

Tool makeBullNoseEndMill(int number, double diameter, double cornerRadius, double fluteLength,
                         double overallLength) {
    Tool t = makeFlatEndMill(number, diameter, fluteLength, overallLength);
    t.type = ToolType::BullNoseEndMill;
    t.name = fmt::format("Ø{:g} R{:g} bull-nose end mill", diameter, cornerRadius);
    t.mill.cornerRadius = cornerRadius;
    t.mill.flutes = 4;
    return t;
}

Tool makeDrill(int number, double diameter, double tipAngle, double fluteLength,
               double overallLength) {
    Tool t;
    t.number = number;
    t.type = ToolType::Drill;
    t.name = fmt::format("Ø{:g} drill", diameter);
    t.mill.diameter = diameter;
    t.mill.tipAngle = tipAngle;
    t.mill.fluteLength = fluteLength;
    t.mill.overallLength = overallLength;
    t.mill.flutes = 2;
    return t;
}

Tool makeChamferMill(int number, double diameter, double tipDiameter, double includedAngle,
                     double overallLength) {
    Tool t;
    t.number = number;
    t.type = ToolType::Chamfer;
    t.name = fmt::format("Ø{:g} {:g}° chamfer mill", diameter, radToDeg(includedAngle));
    t.mill.diameter = diameter;
    t.mill.tipDiameter = tipDiameter;
    t.mill.tipAngle = includedAngle;
    t.mill.fluteLength = (diameter - tipDiameter) / 2.0 / std::tan(includedAngle / 2.0);
    t.mill.overallLength = overallLength;
    t.mill.flutes = 4;
    return t;
}

double typicalDiameter(ToolType type) {
    switch (type) {
    case ToolType::FaceMill:
        return 50.0;
    case ToolType::SlotCutter:
        return 30.0;
    case ToolType::Dovetail:
        return 20.0;
    default:
        return 10.0;
    }
}

Tool makeDefaultTool(ToolType type, int number, std::optional<double> diameter) {
    const double d = diameter ? *diameter : typicalDiameter(type);
    const double oal = std::max(50.0, 6.0 * d);
    Tool t;
    switch (type) {
    case ToolType::BallEndMill:
        t = makeBallEndMill(number, d, 2.0 * d, oal);
        break;
    case ToolType::BullNoseEndMill:
        t = makeBullNoseEndMill(number, d, d / 10.0, 2.0 * d, oal);
        break;
    case ToolType::Drill:
        t = makeDrill(number, d, degToRad(118.0), 5.0 * d, oal + 3.0 * d);
        break;
    case ToolType::SpotDrill:
        t = makeDrill(number, d, degToRad(90.0), d, oal);
        break;
    case ToolType::Chamfer:
    case ToolType::Engraver:
        t = makeChamferMill(number, d, type == ToolType::Engraver ? 0.2 : 0.0,
                            degToRad(type == ToolType::Engraver ? 60.0 : 90.0), oal);
        break;
    case ToolType::CenterDrill:
        t = makeDrill(number, d, degToRad(118.0), d, oal);
        t.mill.tipDiameter = d / 2.5;
        t.mill.tipLength = d / 2.0;
        break;
    case ToolType::FaceMill:
        // An arbor-mounted cutter: a 45 degree edge, as most face mills have, an edge a tenth of
        // the diameter tall, the body 0.8 and the arbor 0.4 of it.
        t = makeFlatEndMill(number, d, d / 10.0, std::max(50.0, 1.2 * d));
        t.mill.taperAngle = degToRad(45.0);
        t.mill.bodyLength = 0.8 * d;
        t.mill.shankDiameter = 0.4 * d;
        t.mill.flutes = 5;
        break;
    case ToolType::Dovetail:
        // 60 degrees between its bottom and its edge: 30 from the axis. The neck and the shank
        // are half the diameter, under the cutter's top.
        t = makeFlatEndMill(number, d, d / 4.0, std::max(50.0, 3.0 * d));
        t.mill.taperAngle = degToRad(30.0);
        t.mill.neckDiameter = d / 2.0;
        t.mill.neckLength = d;
        t.mill.shankDiameter = d / 2.0;
        break;
    case ToolType::SlotCutter:
        // A disc on a neck and a shank a third of its diameter.
        t = makeFlatEndMill(number, d, d / 9.0, std::max(50.0, 2.0 * d));
        t.mill.neckDiameter = d / 3.0;
        t.mill.neckLength = 2.0 * d / 3.0;
        t.mill.shankDiameter = d / 3.0;
        break;
    case ToolType::Lollipop:
        t = makeFlatEndMill(number, d, d, oal);
        t.mill.neckDiameter = d / 2.0;
        t.mill.neckLength = 3.0 * d;
        break;
    case ToolType::Tap:
    case ToolType::ThreadMill:
        t = makeFlatEndMill(number, d, 2.0 * d, oal);
        t.mill.threadPitch = 1.5;
        break;
    case ToolType::Probe:
        // A stylus of this ball diameter on a probe body (typical proportions; set the probe's
        // own from its maker's data and its calibration).
        t = makeFlatEndMill(number, d, std::max(50.0, 8.0 * d), 0.0);
        t.mill.overallLength = t.mill.fluteLength + 60.0;
        t.mill.flutes = 1;
        t.mill.neckDiameter = d / 2.0;
        t.mill.shankDiameter = std::max(40.0, 2.0 * d);
        break;
    case ToolType::BarPuller:
        // Sized around the bar it grips: a body over it, the jaws as deep as the bar.
        t = makeFlatEndMill(number, d + 20.0, d, std::max(80.0, 3.0 * d));
        t.mill.tipDiameter = d;
        t.mill.shankDiameter = 25.0;
        t.mill.flutes = 1;
        break;
    case ToolType::Form:
        t = makeFlatEndMill(number, d, d, oal);
        t.mill.formProfile = {{0.0, 0.0}, {d / 2.0, d / 4.0}, {d / 2.0, d}};
        break;
    case ToolType::TurningInsert:
    case ToolType::GroovingInsert:
    case ToolType::ThreadingInsert:
    case ToolType::PartingInsert:
        t.number = number;
        t.insert.inscribedCircle = 12.7;
        t.insert.noseRadius = 0.8;
        t.insert.thickness = 4.76;
        t.insert.reliefAngle = type == ToolType::TurningInsert ? 0.0 : degToRad(7.0);
        t.insert.width = 3.0;
        t.insert.threadPitch = 1.5;
        break;
    default:
        t = makeFlatEndMill(number, d, 2.0 * d, oal);
        break;
    }
    t.type = type;
    t.name =
        fmt::format("{} {}", displayName(type),
                    isTurningTool(type) ? std::string() : fmt::format("Ø{:g}", t.mill.diameter));
    while (!t.name.empty() && t.name.back() == ' ') {
        t.name.pop_back();
    }
    if (type != ToolType::Probe) {
        t.presets.push_back(
            defaultPreset(t)); // a probe does not cut: its feeds are its operations'
    }
    return t;
}

Tool retypedTool(const Tool& tool, ToolType type) {
    const double d = tool.mill.diameter;
    Tool fresh =
        makeDefaultTool(type, tool.number, d > 0.0 ? std::optional<double>(d) : std::nullopt);
    fresh.id = tool.id;
    fresh.unit = tool.unit;
    fresh.presets = tool.presets;
    fresh.holderId = tool.holderId;
    fresh.stickout = isTurningTool(type) ? 0.0 : tool.stickout;
    fresh.mill.overallLength = std::max(fresh.mill.overallLength, fresh.stickout);
    return fresh;
}

CuttingPreset defaultPreset(const Tool& tool) {
    constexpr double kPerMin = 1000.0 / 60.0; // m/min -> mm/s
    CuttingPreset p;
    p.name = "Default";
    p.materialGroup = "general";
    const double d = tool.mill.diameter;
    double plungeShare = 0.5; // of the cutting feed
    auto vc = [&](double metresPerMinute) {
        p.surfaceSpeed = metresPerMinute * kPerMin;
    };
    switch (tool.type) {
    case ToolType::Drill:
        vc(70.0);
        p.feedPerTooth = std::clamp(0.01 * d, 0.02, 0.2);
        plungeShare = 1.0;
        break;
    case ToolType::SpotDrill:
    case ToolType::CenterDrill:
        vc(40.0);
        p.feedPerTooth = 0.03;
        plungeShare = 1.0;
        break;
    case ToolType::Chamfer:
    case ToolType::Engraver:
        vc(100.0);
        p.feedPerTooth = 0.02;
        break;
    case ToolType::Tap:
        vc(10.0); // the feed is the pitch
        plungeShare = 1.0;
        break;
    case ToolType::Reamer:
        vc(20.0);
        p.feedPerTooth = 0.05;
        plungeShare = 1.0;
        break;
    case ToolType::BoringBar:
        vc(100.0);
        p.feedPerTooth = 0.05;
        plungeShare = 1.0;
        break;
    case ToolType::TurningInsert:
        vc(200.0);
        p.feedPerTooth = 0.2;   // feed per revolution
        p.leadFeedPerRev = 0.2; // on and off the cut
        p.axialDepth = 2.0;     // depth of cut
        if (tool.solid) {       // a micro tool: light cuts, as far as it is rated
            vc(80.0);
            p.feedPerTooth = 0.03;
            p.leadFeedPerRev = 0.03;
            p.axialDepth = tool.solid->maxDepth > 0.0 ? tool.solid->maxDepth : 0.5;
        }
        break;
    case ToolType::GroovingInsert:
        vc(150.0);
        p.feedPerTooth = 0.05;
        p.partOffEndFeed = 0.025;
        break;
    case ToolType::ThreadingInsert:
        vc(120.0); // the feed is the pitch
        break;
    case ToolType::BarPuller:
        // No spindle and no cut: onto the bar at the plunge feed, the pull at its own. A start
        // to check against the machine, like every default.
        p.plungeFeed = 500.0 / 60.0;
        p.pullFeed = 1000.0 / 60.0;
        p.coolant = Coolant::Off;
        break;
    case ToolType::PartingInsert:
        vc(120.0);
        p.feedPerTooth = 0.05;
        p.partOffEndFeed = 0.025;
        break;
    default: // end mills and other milling cutters
        vc(150.0);
        p.feedPerTooth = std::clamp(0.008 * d, 0.01, 0.12);
        p.axialDepth = 0.5 * d;
        // A face mill and a dovetail cutter are wider than their cutting edge is tall: not
        // deeper than the edge (DL-0111).
        if ((tool.type == ToolType::FaceMill || tool.type == ToolType::Dovetail) &&
            tool.mill.fluteLength > 0.0) {
            p.axialDepth = std::min(p.axialDepth, tool.mill.fluteLength);
        }
        p.radialDepth = 0.4 * d;
        break;
    }
    if (!isTurningTool(tool.type) && tool.type != ToolType::BarPuller) {
        // Whole numbers of mm/min: exact values in files, and easy ones to read.
        const double vf = p.feedRate(d, tool.mill.flutes);
        p.plungeFeed = std::round(plungeShare * vf * 60.0) / 60.0;
        p.rampFeed = std::round(vf * 60.0) / 60.0;
        p.leadFeed = p.rampFeed;
        p.linkFeed = p.rampFeed;
    }
    return p;
}

} // namespace ocam::tooling
