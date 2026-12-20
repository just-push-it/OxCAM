// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// See DL-0110 for the mapping and for where each name below was read from.

#include "ocam/tooling/FusionImport.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/foundation/Units.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

namespace ocam::tooling {
namespace {

constexpr double kMmPerFoot = 304.8;
/// Lengths closer than this are the same [mm].
constexpr double kSame = 1e-6;
/// How far the file's own spindle speed or feed rate may be from the one its cutting speed or
/// feed per tooth gives before a note says so.
constexpr double kRateTolerance = 1e-3;
/// How far the file's assembly gauge length may be from the one its holder and stickout give
/// before a note says so [mm].
constexpr double kGaugeTolerance = 0.01;

std::optional<double> number(const Json& obj, const char* key) {
    if (!obj.is_object()) {
        return std::nullopt;
    }
    const auto it = obj.find(key);
    if (it == obj.end() || !it->is_number()) {
        return std::nullopt;
    }
    return it->get<double>();
}

std::string text(const Json& obj, const char* key) {
    if (!obj.is_object()) {
        return {};
    }
    const auto it = obj.find(key);
    return it != obj.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool flag(const Json& obj, const char* key) {
    if (!obj.is_object()) {
        return false;
    }
    const auto it = obj.find(key);
    return it != obj.end() && it->is_boolean() && it->get<bool>();
}

const Json* object(const Json& obj, const char* key) {
    if (!obj.is_object()) {
        return nullptr;
    }
    const auto it = obj.find(key);
    return it != obj.end() && it->is_object() ? &*it : nullptr;
}

std::optional<LengthUnit> unitOf(const Json& entry) {
    const std::string unit = text(entry, "unit");
    if (unit == "millimeters") {
        return LengthUnit::Millimeter;
    }
    if (unit == "inches") {
        return LengthUnit::Inch;
    }
    return std::nullopt;
}

/// The id a "guid" gives (some are written in braces); a new one when it is not a UUID.
Uuid idFrom(std::string guid) {
    if (guid.size() >= 2 && guid.front() == '{' && guid.back() == '}') {
        guid = guid.substr(1, guid.size() - 2);
    }
    const auto id = Uuid::parse(guid);
    return id && !id->isNil() ? *id : Uuid::generate();
}

bool sameOutline(const Holder& a, const Holder& b) {
    const auto& va = a.profile.vertices();
    const auto& vb = b.profile.vertices();
    const bool sameGauge = a.gaugeLine.has_value() == b.gaugeLine.has_value() &&
                           (!a.gaugeLine || std::abs(*a.gaugeLine - *b.gaugeLine) < kSame);
    return sameGauge && va.size() == vb.size() &&
           std::equal(va.begin(), va.end(), vb.begin(),
                      [](const geom2d::Vertex& p, const geom2d::Vertex& q) {
                          return (p.p - q.p).norm() < kSame && std::abs(p.bulge - q.bulge) < kSame;
                      });
}

/// A holder from its "segments": cones stacked from the face the tool comes out of, each with a
/// height and the diameters at its lower and upper end. They end at the gauge line, unless the
/// holder's "gaugeLength" (from the same face) puts it lower: then the segments above it are
/// the part in the spindle.
std::optional<Holder> holderFrom(const Json& j) {
    const auto unit = unitOf(j);
    const auto segments = j.find("segments");
    if (!unit || segments == j.end() || !segments->is_array() || segments->empty()) {
        return std::nullopt;
    }
    std::vector<geom2d::Vertex> v;
    const auto add = [&](double radius, double height) {
        if (v.empty() || (v.back().p - Vec2(radius, height)).norm() > kSame) {
            v.push_back({{radius, height}, 0.0});
        }
    };
    double height = 0.0;
    add(0.0, 0.0);
    for (const Json& segment : *segments) {
        const auto lower = number(segment, "lower-diameter");
        const auto upper = number(segment, "upper-diameter");
        const auto tall = number(segment, "height");
        if (!lower || !upper || !tall || *lower < 0.0 || *upper < 0.0 || *tall < 0.0) {
            return std::nullopt;
        }
        add(toMm(*lower, *unit) / 2.0, height);
        height += toMm(*tall, *unit);
        add(toMm(*upper, *unit) / 2.0, height);
    }
    add(0.0, height);
    Holder h;
    h.id = idFrom(text(j, "guid"));
    h.kind = HolderKind::Milling;
    h.name = text(j, "description");
    h.vendor = text(j, "vendor");
    h.partNumber = text(j, "product-id");
    h.profile = geom2d::Polyline(std::move(v), false);
    // 0, absent or the top: the top of the segments.
    if (const auto gauge = number(j, "gaugeLength")) {
        const double mm = toMm(*gauge, *unit);
        if (mm > kSame && mm < height - kSame) {
            h.gaugeLine = mm;
        }
    }
    return h;
}

/// The id of `h` among `holders`, adding it when it is not there. The file repeats a holder with
/// every tool that uses it: one of the same id and outline is the same holder. A holder with an
/// id the list has and another outline is another holder, with an id of its own.
Uuid intern(Holder h, std::vector<Holder>& holders) {
    for (const Holder& have : holders) {
        if (sameOutline(have, h) && (have.id == h.id || have.name == h.name)) {
            return have.id;
        }
    }
    if (std::any_of(holders.begin(), holders.end(),
                    [&](const Holder& have) { return have.id == h.id; })) {
        h.id = Uuid::generate();
    }
    holders.push_back(std::move(h));
    return holders.back().id;
}

struct Reader {
    using Kind = ImportNote::Kind;
    std::vector<std::string>& notes;
    std::vector<ImportNote>& details;
    int feedPerRevDrills = 0; ///< Drill presets whose feed the file gives per revolution.
    int plungeFeedDrills = 0; ///< Drill presets whose feed the file gives as a plunge feed.

    using About = ImportNote::About;
    void add(Kind kind, About about, const std::string& name, const std::string& preset,
             std::string text) {
        notes.push_back(about == About::Preset
                            ? fmt::format("'{}' preset '{}': {}", name, preset, text)
                            : fmt::format("'{}': {}", name, text));
        details.push_back({kind, about, name, preset, std::move(text), Uuid{}});
    }
    template <typename... Args>
    void note(Kind kind, const std::string& name, fmt::format_string<Args...> format,
              Args&&... args) {
        add(kind, About::Tool, name, {}, fmt::format(format, std::forward<Args>(args)...));
    }

    /// A note when the file's assembly gauge length is not what the tool's stickout and holder
    /// give here.
    void checkGauge(const Json& entry, const Tool& tool, const std::vector<Holder>& holders,
                    LengthUnit unit) {
        const Json* geometry = object(entry, "geometry");
        const auto stated = geometry ? number(*geometry, "assemblyGaugeLength") : std::nullopt;
        if (!stated || !tool.holderId) {
            return;
        }
        const auto holder = std::find_if(holders.begin(), holders.end(),
                                         [&](const Holder& h) { return h.id == *tool.holderId; });
        if (holder == holders.end()) {
            return;
        }
        const double file = toMm(*stated, unit);
        const double here = gaugeLength(tool, &*holder);
        if (std::abs(file - here) > kGaugeTolerance) {
            note(Kind::Check, tool.name,
                 "the file's assembly gauge length ({}) is not its stickout and holder's ({}): "
                 "check them",
                 lengthText(file, unit), lengthText(here, unit));
        }
    }

    CuttingPreset preset(const Json& j, const Tool& tool) {
        const LengthUnit unit = tool.unit;
        const auto note = [&](std::string said) {
            add(Kind::Changed, About::Preset, tool.name, text(j, "name"), std::move(said));
        };
        const double diameter = tool.mill.diameter;
        const int flutes = tool.mill.flutes;
        CuttingPreset p;
        p.id = idFrom(text(j, "guid"));
        p.name = text(j, "name");
        p.rampAngle = 0.0;
        p.coolant = Coolant::Off;

        // The cutting speed is in m/min or ft/min, the spindle speed in rev/min.
        const auto n = number(j, "n");
        if (const auto vc = number(j, "v_c")) {
            p.surfaceSpeed =
                *vc * (unit == LengthUnit::Inch ? kMmPerFoot : 1000.0) / kSecondsPerMinute;
            const double shown = p.spindleSpeed(diameter) * kSecondsPerMinute;
            if (n && std::abs(shown - *n) > kRateTolerance * std::max(1.0, *n)) {
                note(fmt::format(
                    "the file's spindle speed ({:g} rpm) is not the one its cutting speed "
                    "gives ({:g} rpm): the cutting speed was imported",
                    *n, shown));
            }
        } else if (n) {
            p.surfaceSpeed = *n * kPi * diameter / kSecondsPerMinute; // the same speed, as vc
        }

        // Feed per tooth. A drill's feed is given per revolution or as its plunge feed rate:
        // the same feed, per tooth (ADR-0004: the feed rate shown is the one the file states).
        const auto perMinute = [&](const char* key) -> std::optional<double> {
            const auto value = number(j, key);
            return value ? std::optional(toMm(*value, unit)) : std::nullopt; // [mm/min]
        };
        const double teethPerMinute = n ? *n * std::max(flutes, 0) : 0.0;
        if (const auto fz = number(j, "f_z")) {
            p.feedPerTooth = toMm(*fz, unit);
            const auto vf = perMinute("v_f");
            const double shown = p.feedRate(diameter, flutes) * kSecondsPerMinute;
            if (vf && std::abs(shown - *vf) > kRateTolerance * std::max(1.0, *vf)) {
                note(fmt::format(
                    "the file's feed rate ({:g} mm/min) is not the one its feed per tooth "
                    "gives ({:g} mm/min): the feed per tooth was imported",
                    *vf, shown));
            }
        } else if (const auto vf = perMinute("v_f"); vf && teethPerMinute > 0.0) {
            p.feedPerTooth = *vf / teethPerMinute;
        } else if (tool.type == ToolType::Drill && flutes > 0) {
            if (const auto fn = number(j, "f_n")) {
                p.feedPerTooth = toMm(*fn, unit) / flutes;
                ++feedPerRevDrills;
            } else if (const auto plunge = perMinute("v_f_plunge");
                       plunge && teethPerMinute > 0.0) {
                p.feedPerTooth = *plunge / teethPerMinute;
                ++plungeFeedDrills;
            }
        }

        if (flag(j, "use-stepdown")) {
            p.axialDepth = toMm(number(j, "stepdown").value_or(0.0), unit);
        }
        if (flag(j, "use-stepover")) {
            p.radialDepth = toMm(number(j, "stepover").value_or(0.0), unit);
        }
        p.rampAngle = degToRad(number(j, "ramp-angle").value_or(0.0));
        const auto feed = [&](const char* key) {
            return feedPerMinToMmPerSec(number(j, key).value_or(0.0), unit);
        };
        p.plungeFeed = feed("v_f_plunge");
        p.rampFeed = feed("v_f_ramp");
        p.leadFeed = feed("v_f_leadIn");
        p.linkFeed = feed("v_f_transition"); // the feed of links at depth
        if (const auto out = number(j, "v_f_leadOut");
            out && std::abs(feedPerMinToMmPerSec(*out, unit) - p.leadFeed) > kSame) {
            note(fmt::format(
                "its lead-out feed ({:g}) is not its lead-in feed ({:g}); leads have one "
                "feed here: the lead-in feed was imported",
                *out, number(j, "v_f_leadIn").value_or(0.0)));
        }

        const std::string coolant = text(j, "tool-coolant");
        if (coolant == "flood") {
            p.coolant = Coolant::Flood;
        } else if (coolant == "air") {
            p.coolant = Coolant::Air;
        } else if (coolant == "tool") {
            p.coolant = Coolant::ThroughTool;
        } else if (!coolant.empty()) {
            note(fmt::format("its coolant '{}' is not one this import knows: set to off", coolant));
        }
        return p;
    }

    /// The tool of one entry of the file; none (with a note) for a type OxCAM does not have.
    std::optional<Tool> tool(const Json& j, LengthUnit unit) {
        const std::string type = text(j, "type");
        Tool t;
        t.id = idFrom(text(j, "guid"));
        t.name = text(j, "description");
        t.unit = unit;
        t.material = text(j, "BMC");
        t.vendor = text(j, "vendor");
        t.partNumber = text(j, "product-id");
        t.productUrl = text(j, "product-link");
        if (const Json* post = object(j, "post-process")) {
            t.comment = text(*post, "comment");
            t.number = std::max(0, static_cast<int>(number(*post, "number").value_or(0.0)));
        } else {
            t.number = 0;
        }
        const Json* geometry = object(j, "geometry");
        if (!geometry) {
            note(Kind::LeftOut, t.name, "the file gives it no geometry: left out");
            return std::nullopt;
        }
        const Json& g = *geometry;
        const auto length = [&](const char* key) {
            return toMm(number(g, key).value_or(0.0), unit);
        };
        MillGeometry& m = t.mill;
        m.diameter = length("DC");
        m.fluteLength = length("LCF");
        m.overallLength = length("OAL");
        m.shankDiameter = length("SFDM");
        m.flutes = static_cast<int>(number(g, "NOF").value_or(0.0));
        t.stickout = length("LB"); // the length below the holder
        const double cornerRadius = length("RE");
        const double taper = number(g, "TA").value_or(0.0);  // from the axis [deg]
        const double point = number(g, "SIG").value_or(0.0); // included [deg]
        // What a note already asks for: validation's sentences about it are not repeated, so a
        // tool has one note for one problem.
        std::vector<std::string_view> noted;

        if (type == "flat end mill") {
            t.type = ToolType::FlatEndMill;
        } else if (type == "ball end mill") {
            t.type = ToolType::BallEndMill;
        } else if (type == "bull nose end mill") {
            t.type = cornerRadius > 0.0 ? ToolType::BullNoseEndMill : ToolType::FlatEndMill;
            m.cornerRadius = cornerRadius;
            if (cornerRadius <= 0.0) {
                note(Kind::Changed, t.name,
                     "a bull nose end mill with no corner radius: imported as a flat "
                     "end mill");
            }
        } else if (type == "face mill") {
            t.type = ToolType::FaceMill;
            m.cornerRadius = cornerRadius;
            m.taperAngle = degToRad(taper);
            // The widest diameter the file states, against the one its edge's angle and height
            // give here.
            const double widest = length("DCX");
            if (widest > 0.0 && std::abs(widest - faceMillWidestDiameter(m)) > 1e-3 * widest) {
                note(Kind::Needs, t.name,
                     "the file's widest diameter ({}) is not what its lead angle and edge height "
                     "give ({}): check them",
                     lengthText(widest, unit), lengthText(faceMillWidestDiameter(m), unit));
            }
        } else if (type == "dovetail mill") {
            t.type = ToolType::Dovetail;
            m.cornerRadius = cornerRadius;
            m.taperAngle = degToRad(taper);
        } else if (type == "drill") {
            t.type = ToolType::Drill;
            m.tipAngle = degToRad(point);
        } else if (type == "counter sink") {
            t.type = ToolType::Chamfer;
            m.tipAngle = degToRad(point);
            m.tipDiameter = length("tip-diameter");
            note(Kind::Changed, t.name, "a countersink: imported as a chamfer mill of its angle");
        } else if (type == "chamfer mill") {
            t.type = ToolType::Chamfer;
            m.tipAngle = degToRad(2.0 * taper);
            m.tipDiameter = length("tip-diameter");
        } else if (type == "tap right hand") {
            t.type = ToolType::Tap;
            m.threadPitch = length("TP");
        } else if (type == "thread mill") {
            t.type = ToolType::ThreadMill;
            m.threadPitch = length("TP");
            if (m.threadPitch <= 0.0 && (number(g, "TPN") || number(g, "TPX"))) {
                // The pitches it cuts, not one: a single-point thread mill (DL-0112).
                m.singlePoint = true;
                m.minPitch = std::min(length("TPN"), length("TPX"));
                m.maxPitch = std::max(length("TPN"), length("TPX"));
                m.threadPitch = 0.0;
            }
        } else if (type == "slot mill") {
            t.type = ToolType::SlotCutter;
        } else if (type == "lollipop mill") {
            t.type = ToolType::Lollipop;
        } else if (type == "probe") {
            // The file gives the stylus: its ball (DC), its stem (SFDM) and LB, the stem's length
            // below the holder with the ball at its end (DL-0112). The probe body's diameter and
            // the trigger offset are not in it: they are a new probe's, and a note says so.
            t.type = ToolType::Probe;
            m.neckDiameter = m.shankDiameter;
            m.flutes = 1;
            m.fluteLength = t.stickout;
            m.overallLength = std::max(m.overallLength, m.fluteLength);
            const Tool typical =
                makeDefaultTool(ToolType::Probe, 0, m.diameter > 0.0 ? m.diameter : 10.0);
            m.shankDiameter = typical.mill.shankDiameter;
            m.triggerOffset = typical.mill.triggerOffset;
            if (m.fluteLength <= 0.0) {
                noted = {"length", "stickout", "stylus must be longer"};
                note(Kind::Needs, t.name,
                     "a probe without its stylus's length below the holder (LB): set its stylus "
                     "length and overall length");
            }
            note(Kind::Check, t.name,
                 "a probe: the file does not give its body diameter or trigger offset. They are "
                 "a new probe's ({} and {}): check them against the probe's data",
                 lengthText(m.shankDiameter, unit), lengthText(m.triggerOffset, unit));
        } else {
            note(Kind::LeftOut, t.name, "a '{}' has no tool type here: left out", type);
            return std::nullopt;
        }

        // The neck: the file's shoulder, where it is narrower than the cutter.
        const double shoulder = length("shoulder-diameter");
        const double shoulderLength = length("shoulder-length");
        if (t.type == ToolType::SlotCutter || t.type == ToolType::Lollipop) {
            // These always have a neck here. Where the file's shoulder ends with the head, what
            // is above the head is the shank: the same shape as a neck of the shank's diameter
            // over the whole tool.
            const double head = t.type == ToolType::Lollipop ? m.diameter : m.fluteLength;
            m.neckDiameter = shoulder;
            m.neckLength =
                shoulderLength <= head + kSame && std::abs(shoulder - m.shankDiameter) < kSame
                    ? m.overallLength
                    : shoulderLength;
        } else if (t.type == ToolType::FaceMill) {
            // The file's shoulder is the cutter body, over its edge. The body is at the widest
            // diameter here: a shoulder of another diameter is said.
            if (shoulderLength > m.fluteLength + kSame) {
                m.bodyLength = shoulderLength;
            }
            const double widest = faceMillWidestDiameter(m);
            if (shoulder > 0.0 && std::abs(shoulder - widest) > 1e-3 * widest) {
                note(Kind::Needs, t.name,
                     "the file's shoulder diameter ({}) is not the widest diameter its lead angle "
                     "and edge height give ({}), which the cutter body has here: check them",
                     lengthText(shoulder, unit), lengthText(widest, unit));
            }
        } else if (t.type == ToolType::Probe) {
            // No neck: its stem is set above.
        } else if (shoulder > 0.0 && shoulder < m.diameter - kSame &&
                   shoulderLength > m.fluteLength + kSame) {
            m.neckDiameter = shoulder;
            m.neckLength = shoulderLength;
        }

        if (const Json* start = object(j, "start-values")) {
            const auto presets = start->find("presets");
            if (presets != start->end() && presets->is_array()) {
                std::set<Uuid> ids;
                for (const Json& pj : *presets) {
                    if (!pj.is_object()) {
                        continue;
                    }
                    CuttingPreset p = preset(pj, t);
                    if (!ids.insert(p.id).second) {
                        p.id = Uuid::generate();
                        ids.insert(p.id);
                    }
                    t.presets.push_back(std::move(p));
                }
            }
        }
        for (const std::string& issue : t.validate()) {
            const bool said = std::any_of(noted.begin(), noted.end(), [&](std::string_view part) {
                return issue.find(part) != std::string::npos;
            });
            if (!said) {
                note(Kind::Needs, t.name, "{}", issue);
            }
        }
        return t;
    }
};

} // namespace

ImportedTools importFusionTools(const Json& doc, std::string_view sourceName) {
    const auto data = doc.is_object() ? doc.find("data") : doc.end();
    if (!doc.is_object() || data == doc.end() || !data->is_array()) {
        throw Error(ErrorCode::Parse,
                    fmt::format("{}: not a tool library exported as JSON (it has no list of "
                                "tools, \"data\")",
                                sourceName));
    }
    ImportedTools out;
    Reader reader{out.notes, out.details};
    std::set<Uuid> ids;
    try {
        for (const Json& entry : *data) {
            if (!entry.is_object()) {
                continue;
            }
            const std::string name = text(entry, "description");
            const auto unit = unitOf(entry);
            if (!unit) {
                reader.note(ImportNote::Kind::LeftOut, name,
                            "its unit '{}' is not 'millimeters' or 'inches': left out",
                            text(entry, "unit"));
                continue;
            }
            if (text(entry, "type") == "holder") {
                if (auto holder = holderFrom(entry)) {
                    intern(std::move(*holder), out.holders);
                } else {
                    reader.note(ImportNote::Kind::LeftOut, name,
                                "the holder's outline could not be read: left out");
                }
                continue;
            }
            const std::size_t firstNote = out.details.size();
            std::optional<Tool> tool = reader.tool(entry, *unit);
            if (!tool) {
                continue;
            }
            if (!ids.insert(tool->id).second) {
                tool->id = Uuid::generate(); // the file has the id twice
                ids.insert(tool->id);
            }
            if (const Json* in = object(entry, "holder")) {
                if (auto holder = holderFrom(*in)) {
                    tool->holderId = intern(std::move(*holder), out.holders);
                } else {
                    reader.note(ImportNote::Kind::Changed, name,
                                "its holder's outline could not be read: imported without "
                                "a holder");
                }
            }
            if (tool->type == ToolType::Probe) {
                reader.checkGauge(entry, *tool, out.holders, *unit);
            }
            for (std::size_t i = firstNote; i < out.details.size(); ++i) {
                out.details[i].tool = tool->id; // the notes of this tool, with the id it keeps
            }
            out.tools.push_back(std::move(*tool));
        }
    } catch (const Json::exception& e) {
        throw Error(ErrorCode::Parse, fmt::format("{}: {}", sourceName, e.what()));
    }
    if (reader.feedPerRevDrills > 0) {
        out.notes.push_back(fmt::format(
            "{} drill preset(s) give the feed per revolution: imported as that feed per tooth "
            "(divided by the flutes), the same feed rate",
            reader.feedPerRevDrills));
        out.details.push_back(
            {ImportNote::Kind::Changed, ImportNote::About::File, {}, {}, out.notes.back(), Uuid{}});
    }
    if (reader.plungeFeedDrills > 0) {
        out.notes.push_back(fmt::format(
            "{} drill preset(s) give the feed as a plunge feed rate: imported as the feed per "
            "tooth that gives that feed rate",
            reader.plungeFeedDrills));
        out.details.push_back(
            {ImportNote::Kind::Changed, ImportNote::About::File, {}, {}, out.notes.back(), Uuid{}});
    }
    return out;
}

ImportedTools importFusionTools(const std::filesystem::path& path) {
    const std::u8string u8 = path.filename().u8string();
    const std::string name(u8.begin(), u8.end());
    return importFusionTools(parseJson(readFileBytes(path), name), name);
}

ImportCounts addImported(ToolLibrary& library, ImportedTools imported, std::string_view folder) {
    ImportCounts counts;
    // Holders first: a tool's holder may get another id here.
    for (Holder& holder : imported.holders) {
        const Uuid was = holder.id;
        const std::size_t before = library.holders.size();
        const Uuid now = intern(std::move(holder), library.holders);
        counts.holders += static_cast<int>(library.holders.size() - before);
        if (now != was) {
            for (Tool& tool : imported.tools) {
                if (tool.holderId == was) {
                    tool.holderId = now;
                }
            }
        }
    }
    const std::string target = imported.tools.empty() ? std::string() : library.addFolder(folder);
    for (Tool& tool : imported.tools) {
        if (library.findTool(tool.id)) {
            ++counts.present;
            continue;
        }
        tool.folder = target;
        library.tools.push_back(std::move(tool));
        ++counts.tools;
    }
    return counts;
}

} // namespace ocam::tooling
