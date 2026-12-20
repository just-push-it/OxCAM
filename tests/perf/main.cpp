// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// oxcam-perf: the toolpath performance suite (#371). Generates every enabled operation of the
// reference projects listed in a cases file, times each one, then simulates each setup and checks
// that nothing failed and nothing gouged the part. Prints a table of operation, time, budget and
// the change since the last run, and fails when an operation fails, gouges or takes longer than
// its budget. Timing needs a quiet machine: it is not a CTest test and CI never runs it. See
// tests/perf/README.md.
//
//   oxcam-perf --cases tests/perf/cases.json [--history <file.json>] [--only <regex>]

#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/sim/Compare.hpp>
#include <ocam/strategies/Common.hpp>

#include <clipper2/clipper.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <numbers>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;
using ocam::Json;
using Clock = std::chrono::steady_clock;

namespace {

struct Result {
    std::string key; ///< "<project>: <operation>"
    std::string type;
    std::optional<double> seconds; ///< Unset when it did not generate.
    std::optional<double> budget;
    std::optional<double> last;
    std::string problem; ///< Empty when it passed.
    /// A gouge the cases file lists as known (an open issue), with why: shown, not failed.
    std::string known;
};

Json readJson(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot read " + file.string());
    }
    return Json::parse(in);
}

std::string hostName() {
    if (const char* h = std::getenv("HOSTNAME"); h && *h) {
        return h;
    }
    std::ifstream in("/etc/hostname");
    std::string name;
    std::getline(in, name);
    return name.empty() ? "this machine" : name;
}

std::string now() {
    const std::time_t t = std::time(nullptr);
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", std::localtime(&t));
    return text;
}

std::string seconds(const std::optional<double>& s) {
    if (!s) {
        return "-";
    }
    char text[32];
    std::snprintf(text, sizeof text, *s < 10.0 ? "%.2f s" : "%.1f s", *s);
    return text;
}

std::string change(const Result& r) {
    if (!r.seconds || !r.last || *r.last <= 0.0) {
        return "-";
    }
    char text[32];
    std::snprintf(text, sizeof text, "%+.0f%%", 100.0 * (*r.seconds - *r.last) / *r.last);
    return text;
}

double secondsSince(Clock::time_point t0) {
    return std::chrono::duration<double>(Clock::now() - t0).count();
}

/// The seconds a fixed piece of work takes: offsets of a ring of circles, the polygon work most
/// toolpaths spend their time in. The test VMs share their host's cores, and while the other
/// VMs are busy every operation runs slower, by up to twice, with no change in the code: this
/// time moves with them, so the table can say when the host and not the program was slow.
double referenceSeconds() {
    // Clipper2 alone, none of OxCAM's code: a slower OxCAM shows in the operations, not here.
    namespace c2 = Clipper2Lib;
    c2::PathsD ring;
    for (int i = 0; i < 24; ++i) {
        const double a = 2.0 * std::numbers::pi * i / 24.0;
        c2::PathD circle;
        for (int j = 0; j < 720; ++j) {
            const double b = 2.0 * std::numbers::pi * j / 720.0;
            circle.emplace_back(40.0 * std::cos(a) + 9.0 * std::cos(b),
                                40.0 * std::sin(a) + 9.0 * std::sin(b));
        }
        ring.push_back(std::move(circle));
    }
    const Clock::time_point t0 = Clock::now();
    std::size_t points = 0;
    for (int k = 0; k < 180; ++k) {
        const c2::PathsD grown = c2::InflatePaths(ring, 0.5 + 0.1 * (k % 40), c2::JoinType::Round,
                                                  c2::EndType::Polygon, 2.0, 6, 0.001);
        const c2::PathsD merged = c2::Union(grown, c2::FillRule::NonZero, 6);
        for (const c2::PathD& path : merged) {
            points += path.size();
        }
    }
    const double seconds = secondsSince(t0);
    return points > 0 ? seconds : 0.0;
}

/// Runs one reference project (an entry of the cases file): generates its enabled operations, then
/// simulates each setup. A project whose entry says why in "gouges" is not checked for gouges;
/// "known_gouges" names operations whose gouge is a known bug (with its issue), not failed.
void runProject(const fs::path& file, const Json& entry, const std::optional<std::regex>& only,
                const Json& history, std::vector<Result>& results,
                std::set<std::string>& typesRun) {
    using namespace ocam::document;
    const Json& budgets = entry.at("budgets");
    const bool gougesExpected = entry.contains("gouges");
    const Json known = entry.value("known_gouges", Json::object());
    const std::string project = file.stem().string();
    ocam::CancelToken cancel; // the simulation's
    ocam::NullProgress progress;
    const Document doc = Document::open(file);
    for (const Setup& setup : doc.project().setups) {
        std::map<ocam::Uuid, ocam::toolpath::Toolpath> generated;
        std::map<ocam::Uuid, std::size_t> resultOf;
        for (const Operation& op : setup.operations) {
            if (!op.enabled) {
                continue;
            }
            Result r;
            r.key = project + ": " + op.name;
            r.type = op.type;
            if (only && !std::regex_search(r.key, *only)) {
                continue;
            }
            if (budgets.contains(op.name)) {
                r.budget = budgets.at(op.name).get<double>();
            } else {
                r.problem = "no budget in the cases file";
            }
            if (history.contains(r.key)) {
                r.last = history.at(r.key).get<double>();
            }
            std::fprintf(stderr, "  %s ...\n", r.key.c_str());
            // Stopped at three times its budget: a case that has run away does not hold the
            // machine for hours.
            ocam::CancelToken stop;
            std::mutex m;
            std::condition_variable done;
            bool finished = false;
            std::thread watchdog([&] {
                std::unique_lock lock(m);
                const auto limit = std::chrono::duration<double>(3.0 * r.budget.value_or(1e9));
                if (!done.wait_for(lock, limit, [&] { return finished; })) {
                    stop.requestCancel();
                }
            });
            const Clock::time_point t0 = Clock::now();
            try {
                generated.emplace(op.id, generateToolpath(doc, setup, op, stop, progress));
                r.seconds = secondsSince(t0);
                typesRun.insert(op.type);
            } catch (const ocam::OperationCancelled&) {
                char text[64];
                std::snprintf(text, sizeof text, "stopped after %.0f s (3 x its budget)",
                              secondsSince(t0));
                r.problem = text;
            } catch (const std::exception& e) {
                r.problem = std::string("did not generate: ") + e.what();
            }
            {
                const std::lock_guard lock(m);
                finished = true;
            }
            done.notify_one();
            watchdog.join();
            if (r.problem.empty() && r.budget && r.seconds && *r.seconds > *r.budget) {
                r.problem = "over budget";
            }
            resultOf.emplace(op.id, results.size());
            results.push_back(std::move(r));
        }
        if (generated.empty()) {
            continue;
        }
        // Simulated only when all of the setup's operations were generated here (not with
        // --only picking some, nor after one failed): the simulation would generate the others.
        const std::size_t enabled =
            static_cast<std::size_t>(std::count_if(setup.operations.begin(), setup.operations.end(),
                                                   [](const Operation& op) { return op.enabled; }));
        if (generated.size() != enabled) {
            std::fprintf(stderr, "  %s: %s not simulated (not every operation generated)\n",
                         project.c_str(), setup.name.c_str());
            continue;
        }
        // The same checks as the simulation tests: each operation simulated without an error,
        // and the final stock nowhere inside the part.
        SimulationOptions options;
        options.toolpathFor = [&](const Operation& op) -> std::optional<ocam::toolpath::Toolpath> {
            const auto it = generated.find(op.id);
            return it == generated.end() ? std::nullopt : std::optional(it->second);
        };
        const Clock::time_point t0 = Clock::now();
        const SetupSimulation sim = simulateSetup(doc, setup.id, options, cancel, progress);
        std::fprintf(stderr, "  %s: %s simulated in %.1f s\n", project.c_str(), setup.name.c_str(),
                     secondsSince(t0));
        for (const OperationSimulation& s : sim.operations) {
            const auto it = resultOf.find(s.operationId);
            if (it != resultOf.end() && !s.error.empty() && results[it->second].problem.empty()) {
                results[it->second].problem = "simulation: " + s.error;
            }
        }
        // Without a comparison (the part could not be meshed) nothing was checked for gouges,
        // not even in a project whose gouges are expected.
        if (!sim.comparison) {
            std::string why = "no gouge check";
            for (const std::string& w : sim.warnings) {
                if (w.find("part could not be meshed") != std::string::npos) {
                    why = "no gouge check: " + w;
                }
            }
            if (setup.modelId) {
                for (const auto& [id, index] : resultOf) {
                    if (results[index].problem.empty()) {
                        results[index].problem = why;
                    }
                }
            }
            continue;
        }
        if (gougesExpected || !sim.comparison->hasGouges()) {
            continue;
        }
        // Each operation answers for the gouge its own moves add (its stock against the part,
        // compared without the chamfers' zones, so a chamfer before it is not blamed): a known
        // gouge excuses only the operation it is listed under. When that cannot be told, every
        // operation is shown the setup's gouge.
        std::map<ocam::Uuid, std::pair<double, double>> added; // operation: depth, volume
        if (sim.partReference) {
            double before = 0.0;
            for (const OperationSimulation& s : sim.operations) {
                const ocam::sim::Comparison c =
                    ocam::sim::compareToPart(s.stockAfter, *sim.partReference);
                if (c.hasGouges() && c.gougeVolume > before) {
                    added[s.operationId] = {c.maxGouge, c.gougeVolume - before};
                }
                before = std::max(before, c.gougeVolume);
            }
        }
        // A gouge that no operation's own comparison shows is blamed on every operation, so
        // it can never go unreported.
        const bool blameEach = sim.partReference && !added.empty();
        for (const auto& [id, index] : resultOf) {
            Result& r = results[index];
            if (!r.problem.empty() && r.problem != "over budget") {
                continue;
            }
            double depth = sim.comparison->maxGouge;
            double volume = sim.comparison->gougeVolume;
            if (blameEach) {
                const auto it = added.find(id);
                if (it == added.end()) {
                    continue;
                }
                std::tie(depth, volume) = it->second;
            }
            char text[96];
            std::snprintf(text, sizeof text, "gouge in %s (%.3f mm deep, %.1f mm3)",
                          setup.name.c_str(), depth, volume);
            const std::string name = r.key.substr(project.size() + 2);
            if (known.contains(name)) {
                r.known = std::string(text) + ", known: " + known.at(name).get<std::string>();
            } else {
                r.problem = text;
            }
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    fs::path casesFile;
    std::optional<fs::path> historyFile;
    std::optional<std::regex> only;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc) {
            casesFile = argv[++i];
        } else if (arg == "--history" && i + 1 < argc) {
            historyFile = argv[++i];
        } else if (arg == "--only" && i + 1 < argc) {
            only = std::regex(argv[++i]);
        } else {
            std::fprintf(stderr, "usage: oxcam-perf --cases <cases.json> [--history <file.json>] "
                                 "[--only <regex>]\n");
            return 2;
        }
    }
    if (casesFile.empty()) {
        std::fprintf(stderr, "oxcam-perf: --cases is required\n");
        return 2;
    }
    try {
        const Json cases = readJson(casesFile);
        Json history = Json::object();
        std::string lastRun;
        double lastReference = 0.0;
        if (historyFile && fs::exists(*historyFile)) {
            const Json h = readJson(*historyFile);
            history = h.value("times", Json::object());
            lastRun = h.value("when", std::string());
            lastReference = h.value("reference", 0.0);
        }

        std::vector<Result> results;
        std::set<std::string> typesRun;
        const double referenceBefore = referenceSeconds();
        const Clock::time_point t0 = Clock::now();
        for (const Json& p : cases.at("projects")) {
            const fs::path file = casesFile.parent_path() / p.at("file").get<std::string>();
            std::fprintf(stderr, "%s\n", file.filename().string().c_str());
            runProject(file, p, only, history, results, typesRun);
        }

        // Every strategy the cases file names must be among those run (a full run only), and
        // every one of them must exist.
        std::vector<std::string> missing;
        for (const Json& t : cases.at("covers")) {
            const std::string type = t.get<std::string>();
            if (!ocam::strategies::findStrategy(type)) {
                missing.push_back(type + " (no such strategy)");
            } else if (!only && !typesRun.contains(type)) {
                missing.push_back(type);
            }
        }

        std::size_t width = std::string("Operation").size();
        for (const Result& r : results) {
            width = std::max(width, r.key.size());
        }
        const double totalSeconds = secondsSince(t0);
        // The slower of the reference before and after: the host's load can change during a run.
        const double reference = std::max(referenceBefore, referenceSeconds());
        std::printf("\nToolpath performance on %s, %s", hostName().c_str(), now().c_str());
        std::printf(lastRun.empty() ? "\n" : " (change since %s)\n", lastRun.c_str());
        std::printf("Reference work: %.2f s", reference);
        if (lastReference > 0.0) {
            const double ratio = reference / lastReference;
            std::printf(" (%+.0f%%)", 100.0 * (ratio - 1.0));
            if (ratio > 1.25 || ratio < 0.75) {
                std::printf(": the host ran at a different speed from the last run, so the "
                            "changes below are partly the host's");
            }
        }
        std::printf("\n\n");
        std::printf("%-*s  %10s  %10s  %7s  %s\n", static_cast<int>(width), "Operation", "Time",
                    "Budget", "Change", "Result");
        int failed = 0;
        for (const Result& r : results) {
            std::printf("%-*s  %10s  %10s  %7s  %s\n", static_cast<int>(width), r.key.c_str(),
                        seconds(r.seconds).c_str(), seconds(r.budget).c_str(), change(r).c_str(),
                        !r.problem.empty() ? r.problem.c_str()
                        : r.known.empty()  ? "ok"
                                           : r.known.c_str());
            failed += r.problem.empty() ? 0 : 1;
        }
        std::printf("\n%zu operations in %.0f s, %d failed\n", results.size(), totalSeconds,
                    failed);
        for (const std::string& m : missing) {
            std::printf("not covered: %s\n", m.c_str());
        }

        if (historyFile) {
            Json times = history;
            for (const Result& r : results) {
                if (r.seconds) {
                    times[r.key] = *r.seconds;
                }
            }
            // Written beside it under a name only this run uses ("x": never an existing file)
            // and renamed over it, so a failed write, or another run writing at the same time,
            // never leaves a partial history.
            const fs::path temp = historyFile->string() + "." +
                                  std::to_string(std::random_device{}()) + "." +
                                  std::to_string(Clock::now().time_since_epoch().count()) + ".tmp";
            const std::string text =
                Json{{"when", now()}, {"reference", reference}, {"times", times}}.dump(2) + '\n';
            std::FILE* out = std::fopen(temp.string().c_str(), "wbx");
            if (!out) {
                throw std::runtime_error("could not create " + temp.string());
            }
            const bool written = std::fwrite(text.data(), 1, text.size(), out) == text.size();
            if (std::fclose(out) != 0 || !written) {
                fs::remove(temp);
                throw std::runtime_error("could not write " + temp.string());
            }
            std::error_code error;
            fs::rename(temp, *historyFile, error);
            if (error) {
                fs::remove(temp);
                throw std::runtime_error("could not replace " + historyFile->string() + ": " +
                                         error.message());
            }
        }
        if (results.empty()) {
            std::printf("no operation matches the filter\n");
        }
        const bool passed = failed == 0 && missing.empty() && !results.empty();
        std::printf("%s\n", passed ? "PERF-PASSED" : "PERF-FAILED");
        return passed ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "oxcam-perf: %s\n", e.what());
        std::printf("PERF-FAILED\n");
        return 1;
    }
}
