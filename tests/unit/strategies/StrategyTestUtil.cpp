// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "StrategyTestUtil.hpp"

#include "ToolpathCompare.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace ocam::strategies::testing {

std::vector<std::vector<Vec2>> cutPassesAt(const toolpath::Toolpath& tp, double z, double tol) {
    toolpath::Toolpath cuts = tp;
    for (auto& m : cuts.moves) {
        if (m.kind != toolpath::MoveKind::Dwell && m.feedClass != toolpath::FeedClass::Cut) {
            m.kind = toolpath::MoveKind::Rapid; // breaks the path there, as a rapid does
        }
    }
    return cutPathsAt(cuts, z, tol);
}

std::vector<std::vector<Vec2>> cutPathsAt(const toolpath::Toolpath& tp, double z, double tol) {
    std::vector<std::vector<Vec2>> paths;
    std::vector<Vec2> current;
    Vec3 pos = tp.start;
    for (const auto& m : tp.moves) {
        const bool atZ = std::abs(pos.z() - z) < 1e-7 && std::abs(m.end.z() - z) < 1e-7;
        if (m.kind == toolpath::MoveKind::Rapid || !atZ || m.kind == toolpath::MoveKind::Cycle) {
            if (!current.empty()) {
                paths.push_back(std::move(current));
                current.clear();
            }
        } else if (m.kind != toolpath::MoveKind::Dwell) {
            if (current.empty()) {
                current.push_back(pos.head<2>());
            }
            if (m.isArc()) {
                const auto pts = toolpath::sampleArc(pos, m, tol);
                for (std::size_t i = 1; i < pts.size(); ++i) {
                    current.push_back(pts[i].head<2>());
                }
            } else {
                current.push_back(m.end.head<2>());
            }
        }
        if (m.kind != toolpath::MoveKind::Dwell) {
            pos = m.end;
        }
    }
    if (!current.empty()) {
        paths.push_back(std::move(current));
    }
    return paths;
}

std::map<double, double> highestEntryStarts(const toolpath::Toolpath& tp) {
    std::map<double, double> out;
    std::optional<double> start; // of the entry under way
    bool afterRapid = false;
    Vec3 from = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        if (m.kind == toolpath::MoveKind::Rapid) {
            afterRapid = true;
            start.reset();
        } else {
            if (afterRapid && m.end.z() < from.z() - 1e-9) {
                start = from.z();
            }
            afterRapid = false;
            if (start && m.feedClass == toolpath::FeedClass::Cut) {
                const double level = std::round(m.end.z() * 1e3) / 1e3;
                const auto [it, fresh] = out.emplace(level, *start);
                if (!fresh) {
                    it->second = std::max(it->second, *start);
                }
                start.reset();
            }
        }
        from = m.end;
    }
    return out;
}

std::vector<Vec3> feedPoints(const toolpath::Toolpath& tp, double tol) {
    std::vector<Vec3> pts;
    for (const auto& run : toolpath::sampleRuns(tp, tol)) {
        if (run.feedClass != toolpath::FeedClass::Rapid) {
            pts.insert(pts.end(), run.points.begin(), run.points.end());
        }
    }
    return pts;
}

std::vector<double> heightsBetweenHoles(const toolpath::Toolpath& tp,
                                        const std::vector<HoleTarget>& holes) {
    const auto nearest = [&](const Vec3& p) {
        return std::min_element(holes.begin(), holes.end(), [&](const auto& a, const auto& b) {
            return (a.position - p.head<2>()).norm() < (b.position - p.head<2>()).norm();
        });
    };
    std::vector<double> out;
    Vec3 at = tp.start;
    for (const toolpath::Move& m : toolpath::expandCycles(tp).moves) {
        if (nearest(at) != nearest(m.end)) {
            out.push_back(std::min(at.z(), m.end.z()));
        }
        at = m.end;
    }
    return out;
}

void checkGolden(const std::string& name, const toolpath::Toolpath& tp) {
    const auto path = std::filesystem::path(OCAM_GOLDEN_DIR) / (name + ".json");
    const char* update = std::getenv("OCAM_UPDATE_GOLDEN");
    if (update && std::string(update) == "1") {
        writeFileAtomic(path, dumpJson(toolpath::toJson(tp)));
        SUCCEED("golden file updated: " << path.string());
        return;
    }
    INFO("golden file " << path.string() << " (regenerate with OCAM_UPDATE_GOLDEN=1 after review)");
    REQUIRE(std::filesystem::exists(path));
    const toolpath::Toolpath expected =
        toolpath::toolpathFromJson(parseJson(readFileBytes(path), name));
    const auto diff = toolpath::compareToolpaths(expected, tp, 1e-5);
    CHECK(diff.value_or("") == "");
}

} // namespace ocam::strategies::testing
