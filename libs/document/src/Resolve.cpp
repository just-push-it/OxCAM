// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Resolve.hpp"

#include "ocam/document/GeometryIds.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>

namespace ocam::document::commands::detail {

[[noreturn]] void refuse(std::string_view command, std::string_view path,
                         const std::string& message) {
    throw CommandError(ErrorCode::InvalidArgument, std::string(command), std::string(path),
                       message);
}

const Setup& findSetupArg(const Project& p, const Json& value, std::string_view command,
                          std::string_view path) {
    const std::string ref = value.get<std::string>();
    if (const auto uuid = Uuid::parse(ref)) {
        if (const Setup* s = p.findSetup(*uuid)) {
            return *s;
        }
    }
    const Setup* found = nullptr;
    for (const Setup& s : p.setups) {
        if (s.name == ref) {
            if (found) {
                refuse(command, path,
                       fmt::format("several setups are named '{}': use the setup's id", ref));
            }
            found = &s;
        }
    }
    if (!found) {
        refuse(command, path, fmt::format("no setup '{}' in the project", ref));
    }
    return *found;
}

OperationIn findOperationArg(const Project& p, const Json& value, std::string_view command,
                             std::string_view path) {
    const std::string ref = value.get<std::string>();
    if (const auto uuid = Uuid::parse(ref)) {
        const Setup* s = nullptr;
        if (const Operation* op = p.findOperation(*uuid, &s)) {
            return {s, op};
        }
    }
    OperationIn found;
    for (const Setup& s : p.setups) {
        for (const Operation& op : s.operations) {
            if (op.name == ref) {
                if (found.op) {
                    refuse(command, path,
                           fmt::format("several operations are named '{}': use the operation's "
                                       "id",
                                       ref));
                }
                found = {&s, &op};
            }
        }
    }
    if (!found.op) {
        refuse(command, path, fmt::format("no operation '{}' in the project", ref));
    }
    return found;
}

const ModelEntry& findModelArg(const Project& p, const Json& value, std::string_view command,
                               std::string_view path) {
    const std::string ref = value.get<std::string>();
    bool ambiguous = false;
    const ModelEntry* m = findModelByRef(p, ref, &ambiguous);
    if (!m) {
        refuse(command, path,
               ambiguous ? fmt::format("several models are named '{}': use the model's id", ref)
                         : fmt::format("no model '{}' in the project", ref));
    }
    return *m;
}

const tooling::Tool& findToolArg(const Project& p, const Json& value, std::string_view command,
                                 std::string_view path) {
    const std::string ref = value.get<std::string>();
    if (const auto uuid = Uuid::parse(ref)) {
        if (const tooling::Tool* t = p.tools.findTool(*uuid)) {
            return *t;
        }
    }
    const tooling::Tool* found = nullptr;
    for (const tooling::Tool& t : p.tools.tools) {
        if (t.name == ref) {
            if (found) {
                refuse(command, path,
                       fmt::format("several tools are named '{}': use the tool's id or T<number>",
                                   ref));
            }
            found = &t;
        }
    }
    if (!found && ref.size() > 1 && (ref[0] == 'T' || ref[0] == 't')) {
        int number = 0;
        const auto [end, ec] = std::from_chars(ref.data() + 1, ref.data() + ref.size(), number);
        if (ec == std::errc() && end == ref.data() + ref.size()) {
            for (const tooling::Tool& t : p.tools.tools) {
                if (t.number == number) {
                    if (found) {
                        refuse(command, path,
                               fmt::format("several tools are {}: use the tool's id", ref));
                    }
                    found = &t;
                }
            }
        }
    }
    if (!found) {
        // As the GUI lists it: "T3 6.8 drill".
        for (const tooling::Tool& t : p.tools.tools) {
            if (fmt::format("T{} {}", t.number, t.name) == ref) {
                if (found) {
                    refuse(command, path,
                           fmt::format("several tools are '{}': use the tool's id", ref));
                }
                found = &t;
            }
        }
    }
    if (!found) {
        refuse(command, path, fmt::format("no tool '{}' in the project", ref));
    }
    return *found;
}

const tooling::CuttingPreset& findPresetArg(const tooling::Tool& tool, const Json& value,
                                            std::string_view command, std::string_view path) {
    const std::string ref = value.get<std::string>();
    const auto uuid = Uuid::parse(ref);
    // By id first: a name that happens to be another preset's id does not hide it.
    if (uuid) {
        for (const tooling::CuttingPreset& c : tool.presets) {
            if (c.id == *uuid) {
                return c;
            }
        }
    }
    const tooling::CuttingPreset* found = nullptr;
    for (const tooling::CuttingPreset& c : tool.presets) {
        if (c.name == ref) {
            if (found) {
                refuse(command, path,
                       fmt::format("{} has several presets named '{}': use the preset's id",
                                   tool.name, ref));
            }
            found = &c;
        }
    }
    if (!found) {
        refuse(command, path, fmt::format("{} has no cutting preset '{}'", tool.name, ref));
    }
    return *found;
}

Json machineCoolantJson(const machine::Machine& machine) {
    const auto names = [](tooling::CoolantSet set) {
        Json j = Json::array();
        for (const tooling::Coolant c : set.members()) {
            j.push_back(std::string(tooling::toString(c)));
        }
        return j;
    };
    Json groups = Json::array();
    for (const machine::CoolantGroup& g : machine.coolantGroups) {
        groups.push_back(Json{{"name", g.name}, {"coolants", names(g.coolants)}});
    }
    Json options = Json::array();
    for (const tooling::CoolantSet c : machine.coolantOptions()) {
        options.push_back(
            Json{{"coolant", tooling::toString(c)}, {"name", machine.coolantName(c)}});
    }
    return Json{{"coolants", names(machine.coolants)},
                {"groups", std::move(groups)},
                {"options", std::move(options)}};
}

} // namespace ocam::document::commands::detail
