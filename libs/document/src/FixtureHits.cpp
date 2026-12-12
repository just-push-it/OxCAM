// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/FixtureHits.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <utility>

namespace ocam::document {
namespace {

/// The tool part as the user calls it, for the start of a sentence.
std::string partName(const std::string& part) {
    if (part == "tool holder") {
        return "the holder";
    }
    if (part == "tool shank") {
        return "the tool's shank";
    }
    return "the tool";
}

std::string capitalized(std::string s) {
    if (!s.empty()) {
        s.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(s.front())));
    }
    return s;
}

/// "a", "a and b", "a, b and c".
std::string both(const std::vector<std::string>& items) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            out += i + 1 == items.size() ? " and " : ", ";
        }
        out += items[i];
    }
    return out;
}

/// Fixes, each of which may hold an "or" of its own: "a", "a; or b", "a; b; or c".
std::string alternatives(const std::vector<std::string>& items) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            out += i + 1 == items.size() ? "; or " : "; ";
        }
        out += items[i];
    }
    return out;
}

std::string angleText(double degrees) {
    const double d = std::round(degrees);
    return fmt::format("{:.0f}°", d >= 360.0 ? 0.0 : d);
}

} // namespace

std::string fixtureHitPlace(const toolpath::FixtureHit& hit, LengthUnit unit) {
    const auto n = [unit](double mm) {
        return lengthNumber(mm, unit);
    };
    const std::string_view u = toString(unit);
    if (hit.copy > 0) {
        // At a copy of a pattern (DL-0121), its place said as at instance 1: the copy names it.
        return hit.instance;
    }
    const std::string at = hit.instance.empty() ? std::string() : hit.instance + ", ";
    if (hit.rotary == "A") {
        return fmt::format("{}A {}, X {} {}", at, angleText(hit.angle), n(hit.tip.x()), u);
    }
    if (hit.rotary == "C") {
        return fmt::format("{}C {}, Z {} {}", at, angleText(hit.angle), n(hit.tip.z()), u);
    }
    return fmt::format("{}X {} Y {} Z {} {}", at, n(hit.tip.x()), n(hit.tip.y()), n(hit.tip.z()),
                       u);
}

std::string fixtureHitLine(const toolpath::FixtureHit& hit, LengthUnit unit) {
    const std::string part = capitalized(partName(hit.toolPart).substr(4)); // without "the "
    if (hit.contact) {
        return fmt::format("{} into '{}' at {}", part, hit.body, fixtureHitPlace(hit, unit));
    }
    return fmt::format("{} {} from '{}' at {}", part, lengthText(hit.distance, unit), hit.body,
                       fixtureHitPlace(hit, unit));
}

std::vector<std::string> fixtureHitMessages(const std::vector<toolpath::FixtureHit>& hits,
                                            LengthUnit unit) {
    std::vector<std::string> out;
    // Contacts first: they are what stops the program from being posted. The fixtures, then the
    // part (DL-0114).
    for (const auto& [contact, onPart] :
         {std::pair{true, false}, {true, true}, {false, false}, {false, true}}) {
        std::vector<const toolpath::FixtureHit*> group;
        for (const toolpath::FixtureHit& h : hits) {
            if (h.contact == contact && h.part == onPart) {
                group.push_back(&h);
            }
        }
        if (group.empty()) {
            continue;
        }
        // The tool parts (from the tip up) and the bodies, as the user calls them.
        // After "the tool" its shank and holder are "its": "The tool and its shank".
        std::vector<std::string> parts;
        for (const char* part : {"tool", "tool shank", "tool holder"}) {
            if (std::any_of(group.begin(), group.end(),
                            [&](const auto* h) { return h->toolPart == part; })) {
                const std::string name = partName(part);
                parts.push_back(parts.empty()                ? name
                                : name == "the tool's shank" ? std::string("its shank")
                                                             : std::string("its holder"));
            }
        }
        if (onPart) {
            // The shank or holder on the part (DL-0114): one short line.
            const bool several = parts.size() > 1;
            // At copies of a pattern (DL-0121): which instances.
            std::vector<std::string> instances;
            for (const auto* h : group) {
                if (!h->instance.empty() &&
                    std::find(instances.begin(), instances.end(), h->instance) == instances.end()) {
                    instances.push_back(h->instance);
                }
            }
            out.push_back(fmt::format("{} {} the part{}", capitalized(both(parts)),
                                      contact ? (several ? "hit" : "hits")
                                              : (several ? "are too close to" : "is too close to"),
                                      instances.empty()
                                          ? std::string()
                                          : fmt::format(" at {}", fmt::join(instances, ", "))));
            continue;
        }
        std::vector<std::string> bodies;
        for (const auto* h : group) {
            const std::string quoted = fmt::format("'{}'", h->body);
            if (std::find(bodies.begin(), bodies.end(), quoted) == bodies.end()) {
                bodies.push_back(quoted);
            }
        }
        // Places: the stretches of moves where any part is too close, overlapping ones as one.
        std::vector<std::pair<std::size_t, std::size_t>> ranges;
        for (const auto* h : group) {
            ranges.emplace_back(h->firstMove, h->lastMove);
        }
        std::sort(ranges.begin(), ranges.end());
        std::size_t places = 0;
        std::size_t reach = 0;
        for (const auto& [first, last] : ranges) {
            if (places == 0 || first > reach + 1) {
                ++places;
                reach = last;
            } else {
                reach = std::max(reach, last);
            }
        }
        const toolpath::FixtureHit& first =
            **std::min_element(group.begin(), group.end(), [](const auto* a, const auto* b) {
                return a->firstMove < b->firstMove;
            });
        const toolpath::FixtureHit& closest =
            **std::min_element(group.begin(), group.end(), [](const auto* a, const auto* b) {
                return a->distance < b->distance;
            });
        const toolpath::FixtureHit& shown = contact ? first : closest;
        const std::string where =
            places == 1 ? fmt::format("at {}", fixtureHitPlace(shown, unit))
                        : fmt::format("in {} places, the {} at {}", places,
                                      contact ? "first" : "closest", fixtureHitPlace(shown, unit));
        const bool several = parts.size() > 1;
        const std::string who = capitalized(both(parts));
        std::string text =
            contact
                ? fmt::format("{} {} into {} {}.", who,
                              several ? "touch or cut" : "touches or cuts", both(bodies), where)
                : fmt::format("{} {} within {} of {} (the setup's fixture clearance is {}) {}.",
                              who, several ? "come" : "comes", lengthText(closest.distance, unit),
                              both(bodies), lengthText(closest.clearance, unit), where);
        // Only the fixes that apply: the tool's own reach for its holder and shank, the
        // operation's extent always, the clearance only where nothing touches.
        const auto has = [&](const char* part) {
            return std::any_of(group.begin(), group.end(),
                               [&](const auto* h) { return h->toolPart == part; });
        };
        const std::string them = bodies.size() > 1 ? "them" : "it";
        std::vector<std::string> fixes;
        if (has("tool holder")) {
            fixes.emplace_back("use a longer stick-out or a slimmer holder");
        }
        if (has("tool shank")) {
            fixes.emplace_back("use a tool with longer flutes or a slimmer shank");
        }
        fixes.push_back(first.rotary.empty()
                            ? fmt::format("keep the operation's selection clear of {}", them)
                            : fmt::format("keep the operation's selection or its range along the "
                                          "rotary axis clear of {}",
                                          them));
        if (!contact) {
            fixes.emplace_back("lower the setup's fixture clearance");
        }
        text += fmt::format(" To fix it: {}.", alternatives(fixes));
        out.push_back(std::move(text));
    }
    return out;
}

std::string fixtureContactRefusal(const std::string& operationName,
                                  const std::vector<toolpath::FixtureHit>& hits, LengthUnit unit) {
    std::vector<toolpath::FixtureHit> contacts;
    std::copy_if(hits.begin(), hits.end(), std::back_inserter(contacts),
                 [](const toolpath::FixtureHit& h) { return h.contact; });
    if (contacts.empty()) {
        return {};
    }
    return fmt::format("'{}' is not posted: it runs into {}. {}", operationName,
                       fixtureHitBodies(contacts, true),
                       fmt::join(fixtureHitMessages(contacts, unit), " "));
}

std::string fixtureHitBodies(const std::vector<toolpath::FixtureHit>& hits, bool contactsOnly) {
    bool part = false;
    bool fixtures = false;
    for (const toolpath::FixtureHit& h : hits) {
        if (h.contact || !contactsOnly) {
            (h.part ? part : fixtures) = true;
        }
    }
    return part && fixtures ? "the part and the workholding"
           : part           ? "the part"
                            : "the workholding";
}

std::string collisionFailure(const std::vector<toolpath::FixtureHit>& hits,
                             const std::vector<std::size_t>& firstOf) {
    // One short line: the first contact along the toolpath, else the first place too close.
    const auto first = std::min_element(hits.begin(), hits.end(), [](const auto& a, const auto& b) {
        return std::pair{!a.contact, a.firstMove} < std::pair{!b.contact, b.firstMove};
    });
    if (first == hits.end()) {
        return {};
    }
    const std::string part = first->toolPart == "tool holder"  ? "Holder"
                             : first->toolPart == "tool shank" ? "Shank"
                                                               : "Tool";
    std::string text =
        fmt::format("{} {} {}", part, first->contact ? "collides with" : "is too close to",
                    first->part ? "the part" : "the workholding");
    if (first->firstMove < firstOf.size()) {
        text += fmt::format(" at move {}", firstOf[first->firstMove] + 1);
    }
    return text;
}

} // namespace ocam::document
