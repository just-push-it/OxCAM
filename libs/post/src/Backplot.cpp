// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// G-code -> Toolpath, read with the codes of the post's dialect (BackplotDialect), and comparison
// against CL toolpaths. Nothing here knows a control's codes: the post declares them.

#include "ocam/post/Post.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Parse.hpp>
#include <ocam/machine/Kinematics.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <sstream>
#include <string_view>
#include <vector>

namespace ocam::post {
namespace {

using toolpath::FeedClass;
using toolpath::Move;
using toolpath::MoveKind;

struct Word {
    char letter;
    double value;
    bool point = false; ///< Written with a decimal point ("P1.5").
};

std::vector<Word> tokenize(std::string_view line, int lineNo) {
    std::vector<Word> words;
    std::size_t i = 0;
    while (i < line.size()) {
        const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(line[i])));
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (c < 'A' || c > 'Z') {
            throw Error(ErrorCode::Parse,
                        fmt::format("line {}: unexpected character '{}'", lineNo, line[i]));
        }
        std::size_t j = i + 1;
        while (j < line.size() && std::isspace(static_cast<unsigned char>(line[j]))) {
            ++j;
        }
        std::size_t k = j;
        while (k < line.size() && (std::isdigit(static_cast<unsigned char>(line[k])) ||
                                   line[k] == '.' || line[k] == '-' || line[k] == '+')) {
            ++k;
        }
        if (k == j) {
            throw Error(ErrorCode::Parse,
                        fmt::format("line {}: word '{}' has no value", lineNo, c));
        }
        std::string number(line.substr(j, k - j));
        const bool point = number.find('.') != std::string::npos;
        if (!number.empty() && number.front() == '+') {
            number.erase(0, 1);
        }
        if (number.empty() || number == "-") { // "X+" or "X-": a sign alone
            throw Error(ErrorCode::Parse,
                        fmt::format("line {}: word '{}' has no value", lineNo, c));
        }
        if (number.back() == '.') {
            number.push_back('0');
        }
        double value = 0.0;
        if (!parseFiniteDouble(number, value)) {
            throw Error(ErrorCode::Parse,
                        fmt::format("line {}: invalid number '{}'", lineNo, number));
        }
        words.push_back({c, value, point});
        i = k;
    }
    return words;
}

std::string stripComments(std::string_view line) {
    std::string out;
    int depth = 0;
    for (char c : line) {
        if (c == ';' && depth == 0) {
            break;
        }
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            depth = std::max(0, depth - 1);
        } else if (depth == 0) {
            out.push_back(c);
        }
    }
    return out;
}

/// A line of a control's macro language (Fanuc Macro B and its kind), which the back-plot does
/// not run (#488): a variable (#100=1, X#101), an expression in brackets, or a statement that
/// starts with IF, WHILE, GOTO, DO or END (after a sequence number). Lines of G-code words never
/// hold those: a word is a letter and a number.
bool isMacroLine(std::string_view line) {
    if (line.find_first_of("#[") != std::string_view::npos) {
        return true;
    }
    std::size_t i = line.find_first_not_of(" \t");
    if (i == std::string_view::npos) {
        return false;
    }
    const auto upper = [&](std::size_t k) {
        return k < line.size()
                   ? static_cast<char>(std::toupper(static_cast<unsigned char>(line[k])))
                   : '\0';
    };
    if (upper(i) == 'N') { // a sequence number first, N10 or N 10
        ++i;
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
        }
        while (i < line.size() && std::isdigit(static_cast<unsigned char>(line[i]))) {
            ++i;
        }
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
        }
    }
    for (const std::string_view keyword : {"IF", "WHILE", "GOTO", "DO", "END"}) {
        bool same = true;
        for (std::size_t k = 0; k < keyword.size() && same; ++k) {
            same = upper(i + k) == keyword[k];
        }
        // Two letters in a row: never a G-code word, which is a letter and a number.
        if (same) {
            return true;
        }
    }
    return false;
}

double moveLength(const Vec3& from, const Move& m) {
    if (m.kind == MoveKind::Dwell) {
        return 0.0;
    }
    if (m.isArc()) {
        const double r =
            (toolpath::planeCoords(from, m.plane) - toolpath::planeCoords(m.center, m.plane))
                .norm();
        const double arc = r * std::abs(toolpath::arcSweep(from, m));
        return std::hypot(arc, toolpath::planeNormal(m.end, m.plane) -
                                   toolpath::planeNormal(from, m.plane));
    }
    return (m.end - from).norm();
}

/// How far `p` is from the arc move `arc` from `start` (a helix where its end is off the plane),
/// and in `along` how far along the arc it is [mm in its plane, from `start`]: for an arc a post
/// wrote as straight lines, whose ends lie on it (#487).
double offArc(const Vec3& start, const Move& arc, const Vec3& p, double& along) {
    const Vec2 c = toolpath::planeCoords(arc.center, arc.plane);
    const Vec2 s = toolpath::planeCoords(start, arc.plane) - c;
    const Vec2 v = toolpath::planeCoords(p, arc.plane) - c;
    const double r = s.norm();
    const double sweep = toolpath::arcSweep(start, arc);
    // The angle from the start, the way the arc turns, in [0, 2pi).
    double angle = std::atan2(s.x() * v.y() - s.y() * v.x(), s.dot(v));
    if (sweep < 0.0) {
        angle = -angle;
    }
    if (angle < 0.0) {
        angle += 2.0 * kPi;
    }
    // Past the end, and so nearer the start than the end the other way round: before the start.
    const double t = angle <= std::abs(sweep)                      ? angle / std::abs(sweep)
                     : angle - std::abs(sweep) < 2.0 * kPi - angle ? 1.0
                                                                   : 0.0;
    along = t * std::abs(sweep) * r;
    const double n0 = toolpath::planeNormal(start, arc.plane);
    const double n1 = toolpath::planeNormal(arc.end, arc.plane);
    // The nearest point of the arc at that angle (clamped to its ends).
    const double a = t * std::abs(sweep) * (sweep < 0.0 ? -1.0 : 1.0);
    const Vec2 on =
        Vec2(s.x() * std::cos(a) - s.y() * std::sin(a), s.x() * std::sin(a) + s.y() * std::cos(a));
    const Vec2 inPlane = v - on;
    return std::hypot(inPlane.norm(), toolpath::planeNormal(p, arc.plane) - (n0 + t * (n1 - n0)));
}

struct MeaningName {
    GMeaning meaning;
    std::string_view name;
};

constexpr MeaningName kMeaningNames[] = {
    {GMeaning::Ignore, "ignore"},
    {GMeaning::Rapid, "rapid"},
    {GMeaning::Linear, "linear"},
    {GMeaning::ArcCw, "arc_cw"},
    {GMeaning::ArcCcw, "arc_ccw"},
    {GMeaning::Dwell, "dwell"},
    {GMeaning::Thread, "thread"},
    {GMeaning::PlaneXY, "plane_xy"},
    {GMeaning::PlaneZX, "plane_zx"},
    {GMeaning::PlaneYZ, "plane_yz"},
    {GMeaning::Inch, "inch"},
    {GMeaning::Millimetre, "mm"},
    {GMeaning::MachinePosition, "machine_position"},
    {GMeaning::CompOff, "comp_off"},
    {GMeaning::CompLeft, "comp_left"},
    {GMeaning::CompRight, "comp_right"},
    {GMeaning::Absolute, "absolute"},
    {GMeaning::Incremental, "incremental"},
    {GMeaning::InverseTime, "inverse_time"},
    {GMeaning::InverseTimeOff, "inverse_time_off"},
    {GMeaning::FeedPerMinute, "feed_per_minute"},
    {GMeaning::FeedPerRev, "feed_per_rev"},
    {GMeaning::SurfaceSpeed, "surface_speed"},
    {GMeaning::SpindleLimit, "spindle_limit"},
    {GMeaning::CycleCancel, "cycle_cancel"},
    {GMeaning::ReturnInitial, "return_initial"},
    {GMeaning::ReturnR, "return_r"},
    {GMeaning::Drill, "drill"},
    {GMeaning::DrillDwell, "drill_dwell"},
    {GMeaning::Peck, "peck"},
    {GMeaning::ChipBreak, "chip_break"},
    {GMeaning::Tap, "tap"},
    {GMeaning::TapLeft, "tap_left"},
    {GMeaning::Bore, "bore"},
    {GMeaning::BoreStop, "bore_stop"},
    {GMeaning::BoreDwell, "bore_dwell"},
    {GMeaning::FineBore, "fine_bore"},
    {GMeaning::TapRadial, "tap_radial"},
    {GMeaning::Polar, "polar"},
    {GMeaning::PolarCIsY, "polar_c_is_y"},
    {GMeaning::PolarXRadius, "polar_x_radius"},
    {GMeaning::PolarOff, "polar_off"},
    {GMeaning::Cylindrical, "cylindrical"},
    {GMeaning::CylindricalY, "cylindrical_y"},
};

/// The canned cycle a meaning starts (as the motion: 73, 74, 76, 81-86, 89), 0 for none.
int cycleMotion(GMeaning m) {
    switch (m) {
    case GMeaning::Drill:
        return 81;
    case GMeaning::DrillDwell:
        return 82;
    case GMeaning::Peck:
        return 83;
    case GMeaning::ChipBreak:
        return 73;
    case GMeaning::Tap:
        return 84;
    case GMeaning::TapLeft:
        return 74;
    case GMeaning::Bore:
        return 85;
    case GMeaning::BoreStop:
        return 86;
    case GMeaning::BoreDwell:
        return 89;
    case GMeaning::FineBore:
        return 76;
    default:
        return 0;
    }
}

constexpr machine::Kinematics kKinematics[] = {
    machine::Kinematics::Mill3,        machine::Kinematics::Mill5TableAC,
    machine::Kinematics::Mill5TableBC, machine::Kinematics::Lathe2,
    machine::Kinematics::Mill4A,       machine::Kinematics::Mill5HeadTableBC,
    machine::Kinematics::Mill5HeadBC,
};

/// The largest G code a dialect can name, in tenths (G9999.9): every code fits an int.
constexpr int kMaxCodeTenths = 99999;

/// "12.1" -> 121; nullopt for anything but a code of at most one decimal, up to G9999.9.
std::optional<int> parseCodeKey(const std::string& key) {
    double value = 0.0;
    std::string text = key;
    if (!text.empty() && (text.front() == 'G' || text.front() == 'g')) {
        text.erase(0, 1);
    }
    if (text.empty() || !parseFiniteDouble(text, value) || value < 0.0) {
        return std::nullopt;
    }
    const double tenths = value * 10.0;
    if (tenths > kMaxCodeTenths || std::abs(tenths - std::round(tenths)) > 1e-6) {
        return std::nullopt;
    }
    return static_cast<int>(std::lround(tenths));
}

std::string codeName(int code) {
    return code % 10 == 0 ? fmt::format("{}", code / 10)
                          : fmt::format("{}.{}", code / 10, code % 10);
}

std::vector<GMeaning> meaningsFromJson(const Json& j, const std::string& where) {
    std::vector<GMeaning> out;
    auto one = [&](const Json& item) {
        if (!item.is_string()) {
            throw Error(ErrorCode::Parse, fmt::format("{}: expected a meaning's name", where));
        }
        const auto m = parseGMeaning(item.get<std::string>());
        if (!m) {
            throw Error(ErrorCode::Parse,
                        fmt::format("{}: unknown meaning '{}'", where, item.get<std::string>()));
        }
        out.push_back(*m);
    };
    if (j.is_array()) {
        for (const Json& item : j) {
            one(item);
        }
    } else {
        one(j);
    }
    return out;
}

Json meaningsToJson(const std::vector<GMeaning>& meanings) {
    if (meanings.size() == 1) {
        return std::string(toString(meanings.front()));
    }
    Json out = Json::array();
    for (const GMeaning m : meanings) {
        out.push_back(std::string(toString(m)));
    }
    return out;
}
} // namespace

std::optional<GMeaning> parseGMeaning(std::string_view name) {
    for (const MeaningName& n : kMeaningNames) {
        if (n.name == name) {
            return n.meaning;
        }
    }
    return std::nullopt;
}

std::string_view toString(GMeaning meaning) noexcept {
    for (const MeaningName& n : kMeaningNames) {
        if (n.meaning == meaning) {
            return n.name;
        }
    }
    return "ignore";
}

BackplotDialect backplotDialectFromJson(const Json& j, const std::string& name) {
    if (!j.is_object()) {
        throw Error(ErrorCode::Parse, fmt::format("{}: verify: expected an object", name));
    }
    BackplotDialect d;
    d.diameter = j.value("diameter", false);
    d.toolWord = j.value("toolWord", false);
    const Json codes = j.value("codes", Json::object());
    if (!codes.is_object()) {
        throw Error(ErrorCode::Parse, fmt::format("{}: verify.codes: expected an object", name));
    }
    for (const auto& [key, value] : codes.items()) {
        const std::string where = fmt::format("{}: verify.codes[\"{}\"]", name, key);
        const auto code = parseCodeKey(key);
        if (!code) {
            throw Error(ErrorCode::Parse, fmt::format("{}: not a G code number", where));
        }
        if (value.is_null()) {
            continue; // taken out of a base dialect
        }
        GCodeRule rule;
        if (value.is_object()) {
            const std::string word = value.value("with", std::string());
            if (word.size() != 1 || !std::isalpha(static_cast<unsigned char>(word[0]))) {
                throw Error(ErrorCode::Parse,
                            fmt::format("{}: 'with' must be one letter, the word", where));
            }
            if (!value.contains("then")) {
                throw Error(ErrorCode::Parse, fmt::format("{}: 'with' needs 'then'", where));
            }
            rule.withWord = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
            rule.meanings = meaningsFromJson(value.at("then"), where);
            if (value.contains("else") && !value.at("else").is_null()) {
                rule.otherwise = meaningsFromJson(value.at("else"), where);
            }
        } else {
            rule.meanings = meaningsFromJson(value, where);
        }
        d.codes[*code] = std::move(rule);
    }
    const Json axes = j.value("axes", Json::object());
    if (!axes.is_object()) {
        throw Error(ErrorCode::Parse, fmt::format("{}: verify.axes: expected an object", name));
    }
    const auto rotaryLetter = [](const Json& v) -> char {
        if (!v.is_string() || v.get<std::string>().size() != 1) {
            return 0;
        }
        const char c =
            static_cast<char>(std::toupper(static_cast<unsigned char>(v.get<std::string>()[0])));
        return c == 'A' || c == 'B' || c == 'C' ? c : 0;
    };
    for (const auto& [kinematics, letters] : axes.items()) {
        const std::string where = fmt::format("{}: verify.axes[\"{}\"]", name, kinematics);
        if (std::ranges::none_of(kKinematics, [&](machine::Kinematics k) {
                return machine::toString(k) == kinematics;
            })) {
            throw Error(ErrorCode::Parse, fmt::format("{}: not a machine's kinematics", where));
        }
        if (!letters.is_object()) {
            throw Error(ErrorCode::Parse, fmt::format("{}: expected an object", where));
        }
        std::map<char, char>& map = d.axes[kinematics];
        for (const auto& [written, axis] : letters.items()) {
            const char from = rotaryLetter(Json(written));
            const char to = rotaryLetter(axis);
            if (from == 0 || to == 0) {
                throw Error(ErrorCode::Parse,
                            fmt::format("{}[\"{}\"]: a rotary word A, B or C for an axis A, B or C",
                                        where, written));
            }
            map[from] = to;
        }
    }
    return d;
}

Json toJson(const BackplotDialect& dialect) {
    Json codes = Json::object();
    for (const auto& [code, rule] : dialect.codes) {
        if (rule.withWord != 0) {
            Json r = {{"with", std::string(1, rule.withWord)},
                      {"then", meaningsToJson(rule.meanings)}};
            if (!rule.otherwise.empty()) {
                r["else"] = meaningsToJson(rule.otherwise);
            }
            codes[codeName(code)] = std::move(r);
        } else {
            codes[codeName(code)] = meaningsToJson(rule.meanings);
        }
    }
    Json out = {{"diameter", dialect.diameter}, {"toolWord", dialect.toolWord}, {"codes", codes}};
    if (!dialect.axes.empty()) {
        Json axes = Json::object();
        for (const auto& [kinematics, letters] : dialect.axes) {
            Json map = Json::object();
            for (const auto& [from, to] : letters) {
                map[std::string(1, from)] = std::string(1, to);
            }
            axes[kinematics] = std::move(map);
        }
        out["axes"] = std::move(axes);
    }
    return out;
}

double defaultVerifyTolerance(const BackplotResult& plotted) {
    return plotted.inch ? toMm(0.00015, LengthUnit::Inch) : 0.0015;
}

BackplotResult backplot(std::string_view gcode, const BackplotOptions& options) {
    BackplotResult result;
    toolpath::Toolpath& path = result.path;
    path.start = Vec3::Zero();

    LengthUnit unit = LengthUnit::Millimeter;
    bool absolute = true;
    int motion = -1; // 0-3, 32 a thread, or 73/74/76/81..86/89 for canned cycles
    double feed = 0.0;
    bool returnToR = true;
    Vec3 pos = Vec3::Zero();
    double cycleZ = 0.0, cycleR = 0.0, cycleQ = 0.0, cycleP = 0.0;
    double cycleI = 0.0, cycleJ = 0.0, cycleK = 0.0; // peck cycles' first peck, reduction, minimum
    // A cycle cancelled (cycle_cancel, rapid, linear) takes its dwell and peck words with it: the
    // next cycle has none it does not give (#397). Z and R stay: a cycle states them anyway.
    auto clearCycleWords = [&] {
        cycleP = cycleQ = 0.0;
        cycleI = cycleJ = cycleK = 0.0;
    };
    bool polar = false;       // polar interpolation on: X and Y in the part's frame
    bool polarRadial = false; // X is a radius there
    bool polarC = false;      // C is the Y there
    double wrapYRadius = 0.0; // Y is a length on a cylinder of this radius
    bool warnedFeed = false;
    bool perRev = false;
    toolpath::ArcPlane plane = toolpath::ArcPlane::XY; // plane_xy / plane_zx / plane_yz
    double rpm = 0.0;
    double pitch = 0.0;
    bool inverseTime = false;
    double inverseF = 0.0;       // inverse-time F [1/min]
    machine::IndexAngles rotary; // A B C [rad]
    Vec3 axis = Vec3::UnitZ();   // tool axis from the rotary positions
    // The rotary words the post writes under another letter on this machine.
    const std::map<char, char>* rotaryLetters = nullptr;
    if (options.machine) {
        const auto it =
            options.dialect.axes.find(std::string(machine::toString(options.machine->kinematics)));
        rotaryLetters = it == options.dialect.axes.end() ? nullptr : &it->second;
    }

    std::string text(gcode);
    // The user's own G-code (G-code inserts): blanked, its lines kept for the line numbers.
    for (const auto& [from, to] : options.skip) {
        for (std::size_t k = from; k < std::min(to, text.size()); ++k) {
            if (text[k] != '\n') {
                text[k] = ' ';
            }
        }
    }
    std::istringstream stream{std::move(text)};
    std::string rawLine;
    int lineNo = 0;
    std::vector<int> macroLines; // read past, said once at the end (#488)
    while (std::getline(stream, rawLine)) {
        ++lineNo;
        result.rotary.resize(path.moves.size(), rotary); // the last block's moves
        std::string line = stripComments(rawLine);
        line.erase(std::remove(line.begin(), line.end(), '\r'), line.end());
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '%') {
            continue;
        }
        if (std::toupper(static_cast<unsigned char>(line[first])) == 'O') {
            continue; // program number
        }
        if (isMacroLine(line)) {
            macroLines.push_back(lineNo);
            continue;
        }
        const auto words = tokenize(line, lineNo);

        std::map<char, double> w;
        std::vector<double> gs;
        std::vector<int> ms;
        // A dwell P with a decimal point is in seconds ("P1.5"), without one in milliseconds.
        double dwellP = 0.0;
        for (const Word& word : words) {
            if (word.letter == 'G') {
                gs.push_back(word.value);
            } else if (word.letter == 'M') {
                ms.push_back(static_cast<int>(std::lround(word.value)));
            } else {
                char letter = word.letter;
                if (rotaryLetters) {
                    if (const auto to = rotaryLetters->find(letter); to != rotaryLetters->end()) {
                        letter = to->second;
                    }
                }
                w[letter] = word.value;
                if (word.letter == 'P') {
                    dwellP = word.point ? word.value : word.value / 1000.0;
                }
            }
        }
        auto has = [&](char c) {
            return w.contains(c);
        };
        // A word anywhere in the block, G and M included: what a code's `with` asks for.
        auto inBlock = [&](char c) {
            return std::ranges::any_of(words, [c](const Word& word) { return word.letter == c; });
        };

        bool home = false;
        bool dwell = false;
        bool newCycle = false;
        bool radialTap = false;
        bool wrapBlock = false;
        bool surfaceSpeed = false;
        bool spindleLimit = false;
        const BackplotDialect& dialect = options.dialect;
        for (double g : gs) {
            const double tenths = g * 10.0; // 54.1 -> 541
            // Only a code a dialect could name: G1 and G01.0 are one, G1.01 none.
            const bool named =
                std::abs(tenths) <= kMaxCodeTenths && std::abs(tenths - std::round(tenths)) <= 1e-6;
            const auto rule = named ? dialect.codes.find(static_cast<int>(std::lround(tenths)))
                                    : dialect.codes.end();
            if (rule == dialect.codes.end()) {
                result.warnings.push_back(fmt::format("line {}: G{} ignored", lineNo, g));
                continue;
            }
            const std::vector<GMeaning>& meanings =
                rule->second.withWord == 0 || inBlock(rule->second.withWord)
                    ? rule->second.meanings
                    : rule->second.otherwise;
            for (const GMeaning meaning : meanings) {
                if (const int cycle = cycleMotion(meaning); cycle != 0) {
                    motion = cycle;
                    newCycle = true;
                    continue;
                }
                switch (meaning) {
                case GMeaning::Ignore:
                    break;
                case GMeaning::Rapid:
                    motion = 0;
                    clearCycleWords();
                    break;
                case GMeaning::Linear:
                    motion = 1;
                    clearCycleWords();
                    break;
                case GMeaning::ArcCw:
                    motion = 2;
                    break;
                case GMeaning::ArcCcw:
                    motion = 3;
                    break;
                case GMeaning::Dwell:
                    dwell = true;
                    break;
                case GMeaning::Thread:
                    motion = 32;
                    break;
                case GMeaning::PlaneXY:
                    plane = toolpath::ArcPlane::XY;
                    break;
                case GMeaning::PlaneZX:
                    plane = toolpath::ArcPlane::ZX;
                    break;
                case GMeaning::PlaneYZ:
                    plane = toolpath::ArcPlane::YZ;
                    break;
                case GMeaning::Inch:
                    unit = LengthUnit::Inch;
                    result.inch = true;
                    break;
                case GMeaning::Millimetre:
                    unit = LengthUnit::Millimeter;
                    break;
                case GMeaning::MachinePosition:
                    home = true;
                    break;
                case GMeaning::CompOff:
                    path.compensation = toolpath::Compensation::None;
                    break;
                case GMeaning::CompLeft:
                    path.compensation = toolpath::Compensation::Left;
                    break;
                case GMeaning::CompRight:
                    path.compensation = toolpath::Compensation::Right;
                    break;
                case GMeaning::Absolute:
                    absolute = true;
                    break;
                case GMeaning::Incremental:
                    absolute = false;
                    break;
                case GMeaning::InverseTime:
                    inverseTime = true;
                    break;
                case GMeaning::InverseTimeOff:
                    inverseTime = false;
                    break;
                case GMeaning::FeedPerMinute:
                    inverseTime = false;
                    perRev = false;
                    break;
                case GMeaning::FeedPerRev:
                    inverseTime = false;
                    perRev = true;
                    break;
                case GMeaning::SurfaceSpeed:
                    surfaceSpeed = true;
                    break;
                case GMeaning::SpindleLimit:
                    spindleLimit = true;
                    break;
                case GMeaning::CycleCancel:
                    motion = -1;
                    clearCycleWords();
                    break;
                case GMeaning::ReturnInitial:
                    returnToR = false;
                    break;
                case GMeaning::ReturnR:
                    returnToR = true;
                    break;
                case GMeaning::TapRadial:
                    radialTap = true;
                    break;
                case GMeaning::Polar:
                    polar = true;
                    polarRadial = false;
                    polarC = false;
                    plane = toolpath::ArcPlane::XY;
                    pos = Vec3(pos.x() * std::cos(rotary.c), pos.x() * std::sin(rotary.c), pos.z());
                    break;
                case GMeaning::PolarCIsY:
                    polarC = true;
                    break;
                case GMeaning::PolarXRadius:
                    polarRadial = true;
                    break;
                case GMeaning::PolarOff:
                    polar = false;
                    if (pos.head<2>().norm() > 1e-9) {
                        rotary.c = std::atan2(pos.y(), pos.x());
                        axis = Vec3(std::cos(rotary.c), std::sin(rotary.c), 0.0);
                    }
                    pos = Vec3(pos.head<2>().norm(), 0.0, pos.z());
                    break;
                case GMeaning::Cylindrical: // C the radius, 0 for off; C in degrees
                    wrapBlock = true;
                    break;
                case GMeaning::CylindricalY: // R or Q the cylinder, neither for off
                    wrapYRadius = has('R')   ? toMm(w['R'], unit)
                                  : has('Q') ? toMm(w['Q'], unit) / 2.0
                                             : 0.0;
                    wrapBlock = true;
                    break;
                default:
                    break; // the cycles, above
                }
            }
        }
        if (wrapBlock) {
            continue;
        }
        if (wrapYRadius > 0.0 && has('Y')) {
            w['C'] = toMm(w['Y'], unit) / wrapYRadius * 180.0 / kPi;
            w.erase('Y');
        }
        if (polar) {
            if (polarC && has('C')) {
                w['Y'] = w['C'];
                w.erase('C');
            }
        }
        for (int m : ms) {
            if (m == 6 && has('T')) {
                path.toolNumber = static_cast<int>(std::lround(w['T']));
                result.toolChanges.push_back(path.toolNumber);
            }
        }
        if (options.dialect.toolWord && has('T') &&
            std::find(ms.begin(), ms.end(), 6) == ms.end()) {
            // T0101: tool 01, offset 01.
            const int t = static_cast<int>(std::lround(w['T']));
            path.toolNumber = t >= 100 ? t / 100 : t;
            result.toolChanges.push_back(path.toolNumber);
        }
        if (has('S') && !surfaceSpeed && !spindleLimit) {
            path.spindleSpeed = w['S'] / 60.0;
            rpm = w['S'];
        }
        if (has('F') && motion != 4) {
            if (inverseTime) {
                inverseF = w['F'];
            } else if (motion == 32) {
                pitch = toMm(w['F'], unit);
            } else if (perRev) {
                feed = toMm(w['F'], unit) * (rpm > 0.0 ? rpm / 60.0 : 1.0);
            } else {
                feed = feedPerMinToMmPerSec(w['F'], unit);
            }
        }
        if (dwell) {
            Move d;
            d.kind = MoveKind::Dwell;
            d.feedClass = FeedClass::Plunge;
            d.end = pos;
            d.dwell = has('P') ? dwellP : (has('X') ? w['X'] : 0.0);
            path.moves.push_back(d);
            continue;
        }
        if (home) {
            continue; // reference return: position becomes machine home (not modelled)
        }

        auto coordinate = [&](char letter, double current) {
            if (!has(letter)) {
                return current;
            }
            // X is a diameter where the dialect says so, but a radius in polar interpolation
            // that reads it as one.
            const bool xDiameter =
                options.dialect.diameter && letter == 'X' && !(polar && polarRadial);
            const double v = toMm(w[letter], unit) * (xDiameter ? 0.5 : 1.0);
            return absolute ? v : current + v;
        };
        bool hasRotary = false;
        for (const char letter : {'A', 'B', 'C'}) {
            if (has(letter)) {
                const double v = w[letter] * kPi / 180.0;
                double& r = letter == 'A' ? rotary.a : letter == 'B' ? rotary.b : rotary.c;
                r = absolute ? v : r + v;
                hasRotary = true;
            }
        }
        if (hasRotary && options.lathe) {
            axis = Vec3(std::cos(rotary.c), std::sin(rotary.c), 0.0); // as solving a live tool
        } else if (hasRotary && options.machine) {
            axis = machine::toolAxis(*options.machine, rotary);
        }
        const bool hasAxis = has('X') || has('Y') || has('Z') || hasRotary;

        if (radialTap) {
            // In along X to the block's X and back to where the tool stands.
            Move m;
            m.kind = MoveKind::Linear;
            m.feedClass = FeedClass::Plunge;
            m.axis = axis;
            m.end = Vec3(coordinate('X', pos.x()), pos.y(), pos.z());
            path.moves.push_back(m);
            m.end = pos;
            path.moves.push_back(m);
            continue;
        }

        if (motion >= 73) {
            // Canned cycle: parameters are modal; a block with X/Y (or the cycle code) drills a
            // hole.
            if (has('Z')) {
                if (!absolute) {
                    result.warnings.push_back(
                        fmt::format("line {}: incremental cycle depths are not supported", lineNo));
                }
                cycleZ = toMm(w['Z'], unit);
            }
            if (has('R')) {
                cycleR = toMm(w['R'], unit);
            } else if (options.lathe && newCycle) {
                cycleR = pos.z(); // without R, a lathe's cycle starts where the tool is
            }
            if (has('Q')) {
                cycleQ = toMm(w['Q'], unit);
            } else if (newCycle) {
                cycleQ = 0.0; // a cycle without one pecks not (a tap after a peck drill)
            }
            if (has('P')) {
                cycleP = dwellP;
            }
            if (motion == 73 || motion == 83 || motion == 76) {
                if (newCycle) {
                    cycleI = cycleJ = cycleK = 0.0;
                }
                cycleI = has('I') ? toMm(w['I'], unit) : cycleI;
                cycleJ = has('J') ? toMm(w['J'], unit) : cycleJ;
                cycleK = has('K') ? toMm(w['K'], unit) : cycleK;
            }
            if (!(has('X') || has('Y') || newCycle)) {
                continue;
            }
            toolpath::DrillCycle c;
            switch (motion) {
            case 73:
                c.type = toolpath::CycleType::ChipBreak;
                break;
            case 82:
                c.type = toolpath::CycleType::Dwell;
                break;
            case 83:
                c.type = toolpath::CycleType::Peck;
                break;
            case 84: // with a peck depth (Q): peck tapping
                c.type = cycleQ > 0.0 ? toolpath::CycleType::TapPeck : toolpath::CycleType::Tap;
                break;
            case 74:
                c.type =
                    cycleQ > 0.0 ? toolpath::CycleType::TapLeftPeck : toolpath::CycleType::TapLeft;
                break;
            case 85:
                c.type = toolpath::CycleType::Bore;
                break;
            case 86:
                c.type = toolpath::CycleType::BoreStop;
                break;
            case 89:
                c.type = toolpath::CycleType::BoreDwell;
                break;
            case 76:
                // The shift by I and J; with Q, its direction is the control's setting, and the
                // spindle's angle always is.
                c.type = toolpath::CycleType::FineBore;
                c.shift = Vec2(cycleI, cycleJ);
                if (has('Q')) {
                    result.warnings.push_back(fmt::format("line {}: a fine bore's shift direction "
                                                          "is the control's setting; not drawn",
                                                          lineNo));
                }
                break;
            default:
                c.type = toolpath::CycleType::Drill;
                break;
            }
            c.topZ = cycleR;
            c.bottomZ = cycleZ;
            c.retractZ = cycleR;
            c.peck = (c.type == toolpath::CycleType::Peck ||
                      c.type == toolpath::CycleType::ChipBreak || toolpath::isPeckTap(c.type))
                         ? cycleQ
                         : 0.0;
            const bool pecks =
                c.type == toolpath::CycleType::Peck || c.type == toolpath::CycleType::ChipBreak;
            const bool bottomDwell =
                c.type == toolpath::CycleType::BoreDwell || c.type == toolpath::CycleType::FineBore;
            if (pecks && cycleI > 0.0) {
                // I: the first peck, each next one J shallower, down to K.
                c.peck = cycleI;
                c.peckReduction = cycleJ;
                c.minPeck = cycleJ > 0.0 ? cycleK : 0.0;
            } else if (c.type == toolpath::CycleType::ChipBreak && cycleK > 0.0) {
                c.cumulativeDepth = cycleK; // with Q: back to R once the pecks add up to K
            }
            c.dwell = c.type == toolpath::CycleType::Dwell || pecks || bottomDwell ? cycleP : 0.0;
            c.feedRate = feed;
            auto it = std::find(path.cycles.begin(), path.cycles.end(), c);
            const int index = static_cast<int>(it - path.cycles.begin());
            if (it == path.cycles.end()) {
                path.cycles.push_back(c);
            }
            const double initialZ = pos.z();
            Move m;
            m.kind = MoveKind::Cycle;
            m.feedClass = FeedClass::Plunge;
            m.axis = axis;
            m.end = Vec3(coordinate('X', pos.x()), coordinate('Y', pos.y()),
                         returnToR ? cycleR : std::max(initialZ, cycleR));
            m.feedRate = feed;
            m.cycle = index;
            path.moves.push_back(m);
            pos = m.end;
            continue;
        }

        if (!hasAxis || motion < 0) {
            continue;
        }
        const Vec3 target(coordinate('X', pos.x()), coordinate('Y', pos.y()),
                          coordinate('Z', pos.z()));
        Move m;
        m.end = target;
        m.axis = axis;
        if (motion == 0) {
            m.kind = MoveKind::Rapid;
            m.feedClass = FeedClass::Rapid;
        } else if (inverseTime && motion == 1) {
            // Inverse time: the move takes 1/F minutes.
            m.kind = MoveKind::Linear;
            m.feedClass = FeedClass::Cut;
            if (inverseF <= 0.0) {
                throw Error(ErrorCode::Parse,
                            fmt::format("line {}: inverse-time move without F", lineNo));
            }
            m.feedRate = (target - pos).norm() * inverseF / 60.0;
            inverseF = 0.0; // F is not modal in inverse time
        } else {
            if (feed <= 0.0 && motion != 32 && !warnedFeed) {
                result.warnings.push_back(
                    fmt::format("line {}: feed move without a feed rate", lineNo));
                warnedFeed = true;
            }
            m.feedRate = feed;
            m.feedClass = FeedClass::Cut;
            if (motion == 1 || motion == 32) {
                m.kind = MoveKind::Linear;
                if (motion == 32) {
                    m.pitch = pitch;
                    m.feedRate = pitch * (rpm > 0.0 ? rpm / 60.0 : 1.0);
                }
            } else {
                m.kind = motion == 2 ? MoveKind::ArcCW : MoveKind::ArcCCW;
                m.plane = plane;
                // The centre's offset words of the plane: I/J (XY), I/K (ZX), J/K (YZ).
                const bool useI = plane != toolpath::ArcPlane::YZ;
                const bool useJ = plane != toolpath::ArcPlane::ZX;
                const bool useK = plane != toolpath::ArcPlane::XY;
                if ((useI && has('I')) || (useJ && has('J')) || (useK && has('K'))) {
                    m.center = Vec3(pos.x() + (useI && has('I') ? toMm(w['I'], unit) : 0.0),
                                    pos.y() + (useJ && has('J') ? toMm(w['J'], unit) : 0.0),
                                    pos.z() + (useK && has('K') ? toMm(w['K'], unit) : 0.0));
                } else if (has('R')) {
                    // Centre from radius: R > 0 short arc, R < 0 long arc.
                    const double r = toMm(w['R'], unit);
                    const Vec2 a = toolpath::planeCoords(pos, plane);
                    const Vec2 b = toolpath::planeCoords(target, plane);
                    const Vec2 mid = 0.5 * (a + b);
                    const double half = 0.5 * (b - a).norm();
                    if (half < 1e-12 || std::abs(r) < half - 1e-9) {
                        throw Error(ErrorCode::Parse,
                                    fmt::format("line {}: arc radius too small", lineNo));
                    }
                    const double h = std::sqrt(std::max(0.0, r * r - half * half));
                    const Vec2 dir = (b - a) / (2.0 * half);
                    const Vec2 left(-dir.y(), dir.x());
                    // CCW short arc: centre to the left of the chord; CW short arc: to the right.
                    double side = motion == 3 ? 1.0 : -1.0;
                    if (r < 0.0) {
                        side = -side;
                    }
                    const Vec2 c = mid + side * h * left;
                    m.center =
                        toolpath::fromPlaneCoords(c, toolpath::planeNormal(pos, plane), plane);
                } else {
                    throw Error(ErrorCode::Parse,
                                fmt::format("line {}: arc without I/J or R", lineNo));
                }
            }
        }
        path.moves.push_back(m);
        pos = target;
    }
    result.rotary.resize(path.moves.size(), rotary);
    if (!macroLines.empty()) {
        constexpr std::size_t kListed = 10;
        std::string lines;
        for (std::size_t k = 0; k < std::min(macroLines.size(), kListed); ++k) {
            lines += fmt::format("{}{}", k == 0 ? "" : ", ", macroLines[k]);
        }
        if (macroLines.size() > kListed) {
            lines += ", ...";
        }
        result.warnings.push_back(fmt::format(
            "{} macro line{} not read (line{} {}): what {} is not drawn", macroLines.size(),
            macroLines.size() == 1 ? "" : "s", macroLines.size() == 1 ? "" : "s", lines,
            macroLines.size() == 1 ? "it does" : "they do"));
    }
    return result;
}

namespace {

/// X, Y, Z [mm] and A, B, C [rad]: where a machine's axes stand.
using Axes = Eigen::Matrix<double, 6, 1>;

Axes axesAt(const Vec3& position, const machine::IndexAngles& rotary) {
    Axes axes;
    axes << position, rotary.a, rotary.b, rotary.c;
    return axes;
}

/// How many of a toolpath's rapids from `first` on are together the program's one straight move
/// from `from` to `to` (DL-0139): each ends on its line in the machine's axes, further along it
/// than the one before, and the last where it ends. 0 when they are not. The toolpath has the tool
/// axis of each move: the rotary axes there are followed from one to the next.
std::size_t rapidsOnLine(const std::vector<Move>& moves, std::size_t first,
                         const machine::Machine& machine, const Axes& from, const Axes& to,
                         double tol) {
    constexpr double kAngleTolerance = 1e-4; // [rad] as tool axes are compared
    Axes tolerance;
    tolerance << tol, tol, tol, kAngleTolerance, kAngleTolerance, kAngleTolerance;
    const Axes line = to - from;
    Eigen::Index lead = 0;
    if (line.cwiseAbs().cwiseQuotient(tolerance).maxCoeff(&lead) <= 1.0) {
        return 0; // it goes nowhere
    }
    machine::IndexAngles rotary{from[3], from[4], from[5]};
    double along = 0.0; // of the line's length
    for (std::size_t k = first; k < moves.size() && moves[k].kind == MoveKind::Rapid; ++k) {
        const std::vector<machine::IndexAngles> solutions =
            machine::axisSolutions(machine, moves[k].axis, &rotary);
        if (solutions.empty()) {
            return 0;
        }
        const auto turn = [&](const machine::IndexAngles& a) {
            return std::abs(a.a - rotary.a) + std::abs(a.b - rotary.b) + std::abs(a.c - rotary.c);
        };
        rotary = *std::ranges::min_element(solutions, {}, turn);
        const Axes at = axesAt(moves[k].end, rotary);
        if (((at - to).cwiseAbs().array() <= tolerance.array()).all()) {
            return k - first + 1;
        }
        const double t = (at[lead] - from[lead]) / line[lead];
        const double slack = tolerance[lead] / std::abs(line[lead]);
        if (t < along - slack || t > 1.0 + slack ||
            ((at - from - t * line).cwiseAbs().array() > tolerance.array()).any()) {
            return 0;
        }
        along = std::max(along, t);
    }
    return 0;
}

} // namespace

std::optional<std::string> compareBackplot(const std::vector<toolpath::Toolpath>& expected,
                                           const toolpath::Toolpath& plotted, double tol,
                                           double* maxDeviation, bool compareFeeds,
                                           double chordTolerance) {
    BackplotResult result;
    result.path = plotted;
    return compareBackplot(expected, result, nullptr, tol, maxDeviation, compareFeeds,
                           chordTolerance);
}

std::optional<std::string> compareBackplot(const std::vector<toolpath::Toolpath>& expected,
                                           const BackplotResult& plottedIn,
                                           const machine::Machine* machine, double tol,
                                           double* maxDeviation, bool compareFeeds,
                                           double chordTolerance) {
    std::vector<std::size_t> plottedFirstOf;
    const toolpath::Toolpath plotted = toolpath::expandCycles(plottedIn.path, {}, &plottedFirstOf);
    double maxDev = 0.0;
    std::size_t pi = 0;
    Vec3 ppos = plotted.start;
    Vec3 paxis = Vec3::UnitZ(); // the tool axis there
    auto advance = [&]() {
        const Move& m = plotted.moves[pi++];
        if (m.kind != MoveKind::Dwell) {
            ppos = m.end;
            paxis = m.axis;
        }
    };
    auto finish = [&](std::optional<std::string> r) {
        if (maxDeviation) {
            *maxDeviation = maxDev;
        }
        return r;
    };

    for (std::size_t k = 0; k < expected.size(); ++k) {
        std::vector<std::size_t> firstOf;
        const toolpath::Toolpath e = toolpath::expandCycles(expected[k], {}, &firstOf);
        // The pitch of the tapping cycle expanded move `mi` comes from, else 0.
        const auto tapPitch = [&](std::size_t mi) {
            const Move& source = expected[k].moves[toolpath::moveBeforeExpansion(firstOf, mi)];
            if (source.kind != MoveKind::Cycle || source.cycle < 0) {
                return 0.0;
            }
            const toolpath::DrillCycle& c =
                expected[k].cycles.at(static_cast<std::size_t>(source.cycle));
            return toolpath::isTap(c.type) ? c.pitch : 0.0;
        };
        const bool multiAxis = toolpath::isMultiAxis(e);
        // A toolpath of dwells only (a dwell insert, DL-0122) does not move the tool: it is found
        // as the program's next dwell wherever the tool is, also after raw code the back-plot
        // skips and before the first toolpath.
        const bool dwellsOnly =
            !e.moves.empty() && std::all_of(e.moves.begin(), e.moves.end(), [](const Move& m) {
                return m.kind == MoveKind::Dwell && m.function == toolpath::MachineFunction::None;
            });
        if (dwellsOnly) {
            // Only rapids and moves that go nowhere come before it: a feed move there is not in
            // the toolpaths.
            while (pi < plotted.moves.size() && plotted.moves[pi].kind != MoveKind::Dwell) {
                const Move& m = plotted.moves[pi];
                if (m.kind != MoveKind::Rapid && moveLength(ppos, m) >= tol) {
                    return finish(fmt::format("toolpath {}: the program has a {} move before its "
                                              "dwell",
                                              k + 1, toolpath::toString(m.kind)));
                }
                advance();
            }
        }
        while (!dwellsOnly && pi < plotted.moves.size() && (ppos - e.start).norm() > tol) {
            advance();
        }
        if (!dwellsOnly && (ppos - e.start).norm() > tol) {
            return finish(
                fmt::format("toolpath {}: the program never reaches its start position", k + 1));
        }
        Vec3 epos = e.start;
        // The tool axis there: a move that turns it is compared, however short (multi-axis).
        Vec3 eaxis = paxis;
        for (const Move& m : e.moves) {
            if (m.kind != MoveKind::Dwell) {
                eaxis = m.axis;
                break;
            }
        }
        const auto sameAxis = [&](const Vec3& a, const Vec3& b) {
            return !multiAxis || (a - b).norm() <= 1e-4;
        };
        for (std::size_t mi = 0; mi < e.moves.size(); ++mi) {
            const Move& em = e.moves[mi];
            if (em.kind != MoveKind::Dwell && moveLength(epos, em) < tol &&
                sameAxis(em.axis, paxis)) {
                epos = em.end;
                eaxis = em.axis;
                continue;
            }
            // A machine function with no dwell is a code the program does not move by (DL-0091).
            if (em.kind == MoveKind::Dwell && em.function != toolpath::MachineFunction::None &&
                em.dwell <= 0.0) {
                continue;
            }
            // Several rapids the post wrote as one straight move of the machine's axes.
            if (machine && multiAxis && em.kind == MoveKind::Rapid && pi > 0 &&
                pi < plotted.moves.size() &&
                (plotted.moves[pi].kind == MoveKind::Rapid ||
                 plotted.moves[pi].kind == MoveKind::Linear) &&
                ((plotted.moves[pi].end - em.end).norm() > tol ||
                 !sameAxis(plotted.moves[pi].axis, em.axis))) {
                const auto rotaryAt = [&](std::size_t move) {
                    return plottedIn.rotary.at(toolpath::moveBeforeExpansion(plottedFirstOf, move));
                };
                const std::size_t joined =
                    rapidsOnLine(e.moves, mi, *machine, axesAt(ppos, rotaryAt(pi - 1)),
                                 axesAt(plotted.moves[pi].end, rotaryAt(pi)), tol);
                if (joined > 0) {
                    mi += joined - 1;
                    maxDev = std::max(maxDev, (plotted.moves[pi].end - e.moves[mi].end).norm());
                    advance();
                    epos = e.moves[mi].end;
                    eaxis = e.moves[mi].axis;
                    continue;
                }
            }
            // Moves near the tolerance may be kept on one side and not the other: rounded to the
            // program's resolution, a toolpath move just over it is just under it, or the other
            // way round (#405). A short move one side has and the other does not is passed over
            // where it leaves the tool where the other side stands, so the two stay in step.
            const auto same = [&](const Move& pm, const Move& want) {
                return (pm.kind == want.kind ||
                        (want.kind == MoveKind::Rapid && pm.kind == MoveKind::Linear)) &&
                       (pm.end - want.end).norm() <= tol;
            };
            const auto matches = [&](const Move& pm) {
                return same(pm, em);
            };
            const auto extra = [&](const Move& pm) {
                const double length = moveLength(ppos, pm);
                return pm.kind != MoveKind::Dwell && !matches(pm) && sameAxis(pm.axis, eaxis) &&
                       (length < tol || (length < 2.0 * tol && (pm.end - epos).norm() <= tol));
            };
            while (pi < plotted.moves.size() && extra(plotted.moves[pi])) {
                advance();
            }
            // Short toolpath moves the program has not: they stay where the program stands, and
            // the program's next move is the toolpath's move after them.
            const auto passedOver = [&] {
                if (pi >= plotted.moves.size() || matches(plotted.moves[pi])) {
                    return false;
                }
                Vec3 from = epos;
                for (std::size_t j = mi; j < e.moves.size(); ++j) {
                    const Move& next = e.moves[j];
                    if (j > mi && same(plotted.moves[pi], next)) {
                        return true;
                    }
                    if (next.kind == MoveKind::Dwell || moveLength(from, next) >= 2.0 * tol ||
                        !sameAxis(next.axis, paxis) || (next.end - ppos).norm() > tol) {
                        return false;
                    }
                    from = next.end;
                }
                return false;
            };
            if (em.kind != MoveKind::Dwell && passedOver()) {
                epos = em.end;
                eaxis = em.axis;
                continue;
            }
            if (pi >= plotted.moves.size()) {
                return finish(
                    fmt::format("toolpath {}: the program ends before move {}", k + 1, mi + 1));
            }
            const auto describe = [&](const char* what, double dev) {
                return fmt::format("toolpath {}, move {} ({}): {} differs by {:.6f} mm", k + 1,
                                   mi + 1, toolpath::toString(em.kind), what, dev);
            };
            // A post may write a rapid as a feed move (no rapids in inverse-time motion on some
            // controls); the end point is still compared, not the feed. Not the other way round.
            const bool rapidAsFeed =
                em.kind == MoveKind::Rapid && plotted.moves[pi].kind == MoveKind::Linear;
            // A post may write an arc as straight lines (a control without arcs in its plane, or
            // without helical ones): each line's end on the arc, in order along it (#487).
            const bool arcAsLines = em.isArc() && plotted.moves[pi].kind == MoveKind::Linear;
            if (plotted.moves[pi].kind != em.kind && !rapidAsFeed && !arcAsLines) {
                return finish(fmt::format("toolpath {}, move {}: expected {}, program has {}",
                                          k + 1, mi + 1, toolpath::toString(em.kind),
                                          toolpath::toString(plotted.moves[pi].kind)));
            }
            if (arcAsLines) {
                const Vec2 centre = toolpath::planeCoords(em.center, em.plane);
                const double radius = (toolpath::planeCoords(epos, em.plane) - centre).norm();
                const double length = radius * std::abs(toolpath::arcSweep(epos, em));
                double reached = 0.0;
                while (true) {
                    const Move& pm = plotted.moves[pi];
                    double along = 0.0;
                    const double dev = offArc(epos, em, pm.end, along);
                    // Between its ends a line is furthest inside the arc where it comes nearest
                    // the centre (in the arc's plane), and its middle shows which way it goes.
                    const Vec2 a = toolpath::planeCoords(ppos, em.plane) - centre;
                    const Vec2 d = toolpath::planeCoords(pm.end, em.plane) -
                                   toolpath::planeCoords(ppos, em.plane);
                    const double nearest = d.squaredNorm() > 0.0
                                               ? std::clamp(-a.dot(d) / d.squaredNorm(), 0.0, 1.0)
                                               : 0.0;
                    double middle = 0.0;
                    double unused = 0.0;
                    const double lineDev =
                        std::max(offArc(epos, em, ppos + nearest * (pm.end - ppos), unused),
                                 offArc(epos, em, 0.5 * (ppos + pm.end), middle));
                    maxDev = std::max({maxDev, dev, lineDev});
                    if (dev > tol) {
                        return finish(describe("a line's end on the arc", dev));
                    }
                    // The post's lines keep within its own tolerance of the arc.
                    if (lineDev > tol + chordTolerance) {
                        return finish(describe("a line between its ends and the arc", lineDev));
                    }
                    // The arc's end (where a full circle's is its start too) ends the lines.
                    const bool atEnd = (pm.end - em.end).norm() <= tol;
                    const double back = std::max(atEnd ? 0.0 : reached - along, reached - middle);
                    if (back > tol) {
                        return finish(describe("the lines' direction along the arc", back));
                    }
                    // The last line goes the rest of the way round: a full circle is all of it.
                    // A line spans the arc its length is the chord of.
                    const double chord = std::sqrt(d.squaredNorm());
                    const double spans =
                        radius > 0.0
                            ? 2.0 * radius * std::asin(std::min(1.0, chord / (2.0 * radius)))
                            : 0.0;
                    if (atEnd && length - reached > spans + tol) {
                        return finish(
                            describe("the lines' way round the arc", length - reached - spans));
                    }
                    reached = std::max(reached, along);
                    if (atEnd || pi + 1 >= plotted.moves.size() ||
                        plotted.moves[pi + 1].kind != MoveKind::Linear) {
                        break;
                    }
                    if (compareFeeds && std::abs(pm.feedRate - em.feedRate) >
                                            std::max(0.51 / 60.0, 1e-6 * em.feedRate)) {
                        return finish(fmt::format(
                            "toolpath {}, move {}: feed {:.1f} mm/min, program has {:.1f}", k + 1,
                            mi + 1, em.feedRate * 60.0, pm.feedRate * 60.0));
                    }
                    advance();
                }
            } else if (em.isArc()) {
                // The post may split long arcs: consume plotted pieces on the same circle.
                while (true) {
                    const Move& pm = plotted.moves[pi];
                    const double centreDev = pm.plane == em.plane
                                                 ? (toolpath::planeCoords(pm.center, em.plane) -
                                                    toolpath::planeCoords(em.center, em.plane))
                                                       .norm()
                                                 : std::numeric_limits<double>::infinity();
                    maxDev = std::max(maxDev, centreDev);
                    if (centreDev > tol) {
                        return finish(describe("arc centre", centreDev));
                    }
                    if ((pm.end - em.end).norm() <= tol || pi + 1 >= plotted.moves.size() ||
                        plotted.moves[pi + 1].kind != em.kind) {
                        break;
                    }
                    advance();
                }
            }
            const Move& pm = plotted.moves[pi];
            const double dev = dwellsOnly ? 0.0 : (pm.end - em.end).norm();
            maxDev = std::max(maxDev, dev);
            if (dev > tol) {
                return finish(describe("end point", dev));
            }
            if (em.kind == MoveKind::Dwell && std::abs(pm.dwell - em.dwell) > 1e-3) {
                return finish(describe("dwell", std::abs(pm.dwell - em.dwell)));
            }
            if (multiAxis) {
                const double axisDev = (pm.axis - em.axis).norm();
                if (axisDev > 1e-4) {
                    return finish(fmt::format("toolpath {}, move {}: tool axis differs by {:.6f}",
                                              k + 1, mi + 1, axisDev));
                }
            }
            double feedTol = std::max(0.51 / 60.0, 1e-6 * em.feedRate);
            // A tap's F is the whole rpm S times its pitch: the rpm rounds by up to half a turn
            // per minute.
            feedTol += 0.5 * tapPitch(mi) / 60.0;
            if (multiAxis && compareFeeds && em.kind == MoveKind::Linear &&
                pm.kind == MoveKind::Linear) {
                // Inverse time: the program gives each move its time, and the positions rounded to
                // its resolution are no measure of a short move's length (one that only turns the
                // part is shorter than that rounding). Where the feed along it differs, its time
                // is compared: 1/F minutes.
                const double expectedLength = moveLength(epos, em);
                const double plottedLength = (pm.end - ppos).norm();
                // No feed is an F of its own, not a rounded one: only a move with no length in the
                // program reads back as 0.
                if (em.feedRate > 0.0 && pm.feedRate <= 0.0 && plottedLength > 0.0) {
                    return finish(
                        fmt::format("toolpath {}, move {}: feed {:.1f} mm/min, program has {:.1f}",
                                    k + 1, mi + 1, em.feedRate * 60.0, pm.feedRate * 60.0));
                }
                feedTol =
                    std::max(feedTol, em.feedRate * 2.0 * tol / std::max(expectedLength, tol));
                if (std::abs(pm.feedRate - em.feedRate) > feedTol && em.feedRate > 0.0 &&
                    pm.feedRate > 0.0 && expectedLength > 0.0 && plottedLength > 0.0) {
                    const double expectedF = 60.0 * em.feedRate / expectedLength;
                    const double programF = 60.0 * pm.feedRate / plottedLength;
                    if (std::abs(programF - expectedF) > std::max(0.051, 1e-3 * expectedF)) {
                        return finish(
                            fmt::format("toolpath {}, move {}: inverse-time feed F{:.3f}, "
                                        "program has F{:.3f}",
                                        k + 1, mi + 1, expectedF, programF));
                    }
                }
                feedTol = std::numeric_limits<double>::infinity();
            }
            if (compareFeeds && em.kind != MoveKind::Rapid && em.kind != MoveKind::Dwell &&
                std::abs(pm.feedRate - em.feedRate) > feedTol) {
                return finish(
                    fmt::format("toolpath {}, move {}: feed {:.1f} mm/min, program has {:.1f}",
                                k + 1, mi + 1, em.feedRate * 60.0, pm.feedRate * 60.0));
            }
            advance();
            epos = em.end;
            if (em.kind != MoveKind::Dwell) {
                eaxis = em.axis;
            }
        }
    }
    return finish(std::nullopt);
}

} // namespace ocam::post
