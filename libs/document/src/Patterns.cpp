// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Patterns.hpp"

#include "ocam/document/Folders.hpp"
#include "ocam/document/Generate.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/ProjectIo.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace ocam::document {

namespace {

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

constexpr int kMaxInstances = 10000;

/// The exact geometry of a picked shape, in the setup's WCS.
struct PickedGeometry {
    cad::SubShapeGeometry g;
    Transform3 toWcs = Transform3::Identity();
};

PickedGeometry picked(const Document& doc, const Setup& setup, const ShapeRef& ref,
                      const std::string& what) {
    const ModelEntry* entry = doc.project().findModel(ref.modelId);
    const cad::Model* model = doc.model(ref.modelId);
    if (!entry || !model) {
        throw userError(fmt::format("the {} is picked on a model that is no longer in the project: "
                                    "pick it again",
                                    what));
    }
    const auto index = cad::matchSubShape(*model, ref.type, ref.signature, ref.index);
    if (!index) {
        throw userError(fmt::format("the {} picked is no longer on the model '{}': pick it again",
                                    what, entry->name));
    }
    return {cad::subShapeGeometry(*model, ref.type, *index), modelToWcs(*entry, setup)};
}

Vec3 directionOf(const Document& doc, const Setup& setup, const PatternDirection& d, int which) {
    Vec3 v = Vec3::UnitX();
    switch (d.axis) {
    case PatternAxis::X:
        v = Vec3::UnitX();
        break;
    case PatternAxis::Y:
        v = Vec3::UnitY();
        break;
    case PatternAxis::Z:
        v = Vec3::UnitZ();
        break;
    case PatternAxis::Picked: {
        const std::string what = fmt::format("pattern's direction {}", which);
        if (!d.shape) {
            throw userError(fmt::format("pick an edge or a face for the {}", what));
        }
        const PickedGeometry p = picked(doc, setup, *d.shape, what);
        using K = cad::SubShapeGeometry::Kind;
        if (p.g.kind != K::Line && p.g.kind != K::Plane) {
            throw userError(fmt::format("the {} must be a straight edge or a flat face", what));
        }
        v = (p.toWcs.linear() * p.g.direction).normalized();
        break;
    }
    }
    return d.flip ? Vec3(-v) : v;
}

std::string number(double v) {
    return fmt::format("{:.6g}", v);
}

} // namespace

PatternAxes patternAxes(const Document& doc, const Setup& setup, const OperationPattern& pattern) {
    PatternAxes axes;
    if (pattern.kind == PatternKind::Linear) {
        axes.first = directionOf(doc, setup, pattern.first, 1);
        if (pattern.second) {
            axes.second = directionOf(doc, setup, *pattern.second, 2);
        }
        return axes;
    }
    switch (pattern.axis) {
    case CircularAxis::SetupZ:
        axes.point = pattern.centre;
        axes.axis = Vec3::UnitZ();
        break;
    case CircularAxis::Rotary:
        // A 4th-axis mill turns the work about the WCS X axis through the WCS origin.
        axes.point = Vec3::Zero();
        axes.axis = Vec3::UnitX();
        break;
    case CircularAxis::Picked: {
        if (!pattern.axisShape) {
            throw userError("pick a cylindrical face or a circular edge for the pattern's axis");
        }
        const PickedGeometry p = picked(doc, setup, *pattern.axisShape, "pattern's axis");
        if (!p.g.hasAxis() || p.g.kind == cad::SubShapeGeometry::Kind::Cone) {
            throw userError("the pattern's axis must be a cylindrical face or a circular edge");
        }
        axes.point = p.toWcs * p.g.point;
        axes.axis = (p.toWcs.linear() * p.g.direction).normalized();
        break;
    }
    }
    return axes;
}

int instanceCount(const OperationPattern& pattern) noexcept {
    if (pattern.kind == PatternKind::Circular) {
        return pattern.count;
    }
    return pattern.first.count * (pattern.second ? pattern.second->count : 1);
}

double circularStep(const OperationPattern& p) noexcept {
    if (!p.equalSpacing) {
        return std::abs(p.angle);
    }
    const double total = std::abs(p.angle);
    const bool allRound = std::abs(std::fmod(total + 1e-9, 360.0)) < 1e-6 && total > 0.0;
    if (allRound) {
        return p.count > 0 ? total / p.count : 0.0;
    }
    return p.count > 1 ? total / (p.count - 1) : 0.0;
}

double linearStep(const PatternDirection& d) noexcept {
    if (d.spacingIs == PatternSpacing::Total) {
        return d.count > 1 ? d.spacing / (d.count - 1) : 0.0;
    }
    return d.spacing;
}

std::string patternProblem(const OperationPattern& p) {
    const auto direction = [](const PatternDirection& d, int which) -> std::string {
        if (d.count < 1) {
            return fmt::format("direction {}'s count must be 1 or more", which);
        }
        if (d.count > 1 && !(d.spacing > 0.0)) {
            return fmt::format("direction {}'s spacing must be more than 0 (flip it to go the "
                               "other way)",
                               which);
        }
        if (d.axis == PatternAxis::Picked && !d.shape) {
            return fmt::format("pick an edge or a face for direction {}", which);
        }
        return {};
    };
    if (p.kind == PatternKind::Linear) {
        if (std::string e = direction(p.first, 1); !e.empty()) {
            return e;
        }
        if (p.second) {
            if (std::string e = direction(*p.second, 2); !e.empty()) {
                return e;
            }
        }
    } else {
        if (p.count < 1) {
            return "the count must be 1 or more";
        }
        if (p.count > 1 && !(std::abs(p.angle) > 0.0)) {
            return "the angle must not be 0";
        }
        if (p.count > 1 && !p.equalSpacing && std::abs(p.angle) * (p.count - 1) > 360.0 + 1e-9) {
            return fmt::format("{} instances {}° apart go more than once round", p.count,
                               number(std::abs(p.angle)));
        }
        if (!(std::abs(p.angle) <= 360.0 + 1e-9)) {
            return "the angle must be 360° or less";
        }
        if (p.axis == CircularAxis::Picked && !p.axisShape) {
            return "pick a cylindrical face or a circular edge for the axis";
        }
    }
    const long long n = p.kind == PatternKind::Circular ? p.count
                                                        : static_cast<long long>(p.first.count) *
                                                              (p.second ? p.second->count : 1);
    if (n > kMaxInstances) {
        return fmt::format("{} instances are more than a pattern takes ({})", n, kMaxInstances);
    }
    for (int s : p.skip) {
        if (s == 1) {
            return "instance 1 is the operations as they are and is always machined: it cannot "
                   "be skipped";
        }
        if (s < 1 || s > n) {
            return fmt::format("there is no instance {} to skip: the pattern has {}", s, n);
        }
    }
    return {};
}

std::vector<PatternInstance> patternInstances(const OperationPattern& p, const PatternAxes& axes) {
    std::vector<PatternInstance> out;
    const std::set<int> skipped(p.skip.begin(), p.skip.end());
    const auto add = [&](int n, const Transform3& t) {
        if (n == 1 || !skipped.contains(n)) {
            out.push_back({n, t});
        }
    };
    if (p.kind == PatternKind::Linear) {
        const int c1 = std::max(1, p.first.count);
        const int c2 = p.second ? std::max(1, p.second->count) : 1;
        const Vec3 d1 = axes.first * linearStep(p.first);
        const Vec3 d2 = p.second ? Vec3(axes.second * linearStep(*p.second)) : Vec3::Zero();
        for (int j = 0; j < c2; ++j) {
            for (int i = 0; i < c1; ++i) {
                Transform3 t = Transform3::Identity();
                t.translation() = static_cast<double>(i) * d1 + static_cast<double>(j) * d2;
                add(i + j * c1 + 1, t);
            }
        }
        return out;
    }
    const double step = degToRad(circularStep(p)) * (p.clockwise ? -1.0 : 1.0);
    for (int k = 0; k < std::max(1, p.count); ++k) {
        Transform3 t = Transform3::Identity();
        if (k > 0) {
            t.linear() = Eigen::AngleAxisd(step * static_cast<double>(k), axes.axis.normalized())
                             .toRotationMatrix();
            t.translation() = axes.point - t.linear() * axes.point;
        }
        add(k + 1, t);
    }
    return out;
}

std::string patternSummary(const OperationPattern& p, LengthUnit unit) {
    std::string s;
    const auto length = [unit](double mm) {
        return fmt::format("{} {}", number(std::stod(lengthNumber(mm, unit))), toString(unit));
    };
    if (p.kind == PatternKind::Linear) {
        if (p.second) {
            s = fmt::format("Linear {} × {}, {} × {}", p.first.count, p.second->count,
                            length(linearStep(p.first)), length(linearStep(*p.second)));
        } else {
            s = fmt::format("Linear {}, {}", p.first.count, length(linearStep(p.first)));
        }
    } else {
        s = fmt::format("Circular {} × {}°", p.count, number(circularStep(p)));
    }
    if (!p.skip.empty()) {
        s += fmt::format(" ({} skipped)", p.skip.size());
    }
    return s;
}

std::vector<const OperationFolder*> enclosingPatterns(const Setup& setup, const Operation& op) {
    std::vector<const OperationFolder*> out;
    std::set<Uuid> seen; // a parent loop in a file stops here
    for (std::optional<Uuid> at = op.folder; at && seen.insert(*at).second;) {
        const OperationFolder* f = findFolder(setup, *at);
        if (!f) {
            break;
        }
        if (f->pattern) {
            out.push_back(f);
        }
        at = f->parent;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

bool MachiningStep::original() const noexcept {
    return std::all_of(at.begin(), at.end(), [](const InstanceAt& a) { return a.number == 1; });
}

namespace {

/// A step while the tree is walked: the operation, where it is moved to, at which instances.
using Steps = std::vector<MachiningStep>;

/// The instances of a folder's pattern; instance 1 alone when it cannot be resolved (generation
/// refuses the operations: patternCopies).
std::vector<PatternInstance> folderInstances(const Document& doc, const Setup& setup,
                                             const OperationFolder& folder) {
    if (!folder.pattern || !patternProblem(*folder.pattern).empty()) {
        return {PatternInstance{}};
    }
    try {
        return patternInstances(*folder.pattern, patternAxes(doc, setup, *folder.pattern));
    } catch (const Error&) {
        return {PatternInstance{}};
    }
}

Steps expand(const Steps& inner, const std::vector<PatternInstance>& instances, const Uuid& folder,
             PatternOrder order) {
    Steps out;
    const auto at = [&](const MachiningStep& s, const PatternInstance& i) {
        MachiningStep m = s;
        m.transform = i.transform * s.transform;
        m.copy = static_cast<std::size_t>(&i - instances.data()) * s.copies + s.copy;
        m.copies = s.copies * instances.size();
        m.at.insert(m.at.begin(), InstanceAt{folder, i.number});
        return m;
    };
    if (order == PatternOrder::ByInstance) {
        for (const PatternInstance& i : instances) {
            for (const MachiningStep& s : inner) {
                out.push_back(at(s, i));
            }
        }
        return out;
    }
    // By operation: each run of one operation's steps at every instance, then the next run.
    for (std::size_t a = 0; a < inner.size();) {
        std::size_t b = a + 1;
        while (b < inner.size() && inner[b].operation == inner[a].operation) {
            ++b;
        }
        for (const PatternInstance& i : instances) {
            for (std::size_t k = a; k < b; ++k) {
                out.push_back(at(inner[k], i));
            }
        }
        a = b;
    }
    return out;
}

Steps walk(const Document& doc, const Setup& setup, const std::vector<SetupItem>& items,
           const std::map<Uuid, std::size_t>& index) {
    Steps out;
    for (const SetupItem& item : items) {
        if (!item.isFolder) {
            if (const auto it = index.find(item.id); it != index.end()) {
                MachiningStep s;
                s.operation = it->second;
                out.push_back(std::move(s));
            }
            continue;
        }
        Steps inner = walk(doc, setup, item.items, index);
        const OperationFolder* folder = findFolder(setup, item.id);
        if (folder && folder->pattern) {
            inner = expand(inner, folderInstances(doc, setup, *folder), folder->id,
                           folder->pattern->order);
        }
        out.insert(out.end(), std::make_move_iterator(inner.begin()),
                   std::make_move_iterator(inner.end()));
    }
    return out;
}

} // namespace

std::vector<MachiningStep> machiningSteps(const Document& doc, const Setup& setup) {
    const machine::Machine* onMachine = findMachineFor(doc.project(), setup);
    // Patterns are for mills (DL-0121): on a lathe the operations are machined once, and
    // generating refuses those in a pattern folder (patternCopies).
    if ((onMachine && onMachine->isLathe()) ||
        std::none_of(setup.folders.begin(), setup.folders.end(),
                     [](const OperationFolder& f) { return f.pattern.has_value(); })) {
        std::vector<MachiningStep> out(setup.operations.size());
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i].operation = i;
        }
        return out;
    }
    std::map<Uuid, std::size_t> index;
    for (std::size_t i = 0; i < setup.operations.size(); ++i) {
        index.emplace(setup.operations[i].id, i);
    }
    Steps steps = walk(doc, setup, setupTree(setup), index);
    // Every operation once at least, in case the tree leaves one out.
    std::vector<bool> seen(setup.operations.size(), false);
    for (const MachiningStep& s : steps) {
        seen[s.operation] = true;
    }
    for (std::size_t i = 0; i < seen.size(); ++i) {
        if (!seen[i]) {
            MachiningStep s;
            s.operation = i;
            steps.push_back(std::move(s));
        }
    }
    return steps;
}

std::size_t timesMachined(const Document& doc, const Setup& setup, const Operation& op) {
    if (enclosingPatterns(setup, op).empty()) {
        return 1;
    }
    std::size_t n = 0;
    for (const MachiningStep& step : machiningSteps(doc, setup)) {
        n += setup.operations[step.operation].id == op.id ? 1 : 0;
    }
    return std::max<std::size_t>(n, 1);
}

std::vector<MachiningStep> patternCopies(const Document& doc, const Setup& setup,
                                         const Operation& op) {
    std::size_t opIndex = 0;
    while (opIndex < setup.operations.size() && setup.operations[opIndex].id != op.id) {
        ++opIndex;
    }
    Steps steps(1);
    steps.front().operation = opIndex;
    const std::vector<const OperationFolder*> folders = enclosingPatterns(setup, op);
    if (!folders.empty()) {
        if (const machine::Machine* m = findMachineFor(doc.project(), setup); m && m->isLathe()) {
            throw userError(fmt::format("pattern folder '{}' is in a setup on a lathe: patterns "
                                        "are for mills for now; make it a plain folder",
                                        folders.front()->name));
        }
    }
    // Innermost first: each outer pattern moves the instances of the patterns inside it.
    for (auto it = folders.rbegin(); it != folders.rend(); ++it) {
        const OperationFolder& f = **it;
        if (const std::string problem = patternProblem(*f.pattern); !problem.empty()) {
            throw userError(fmt::format("pattern folder '{}': {}", f.name, problem));
        }
        std::vector<PatternInstance> instances;
        try {
            instances = patternInstances(*f.pattern, patternAxes(doc, setup, *f.pattern));
        } catch (const Error& e) {
            throw userError(fmt::format("pattern folder '{}': {}", f.name, e.what()));
        }
        steps = expand(steps, instances, f.id, PatternOrder::ByInstance);
    }
    return steps;
}

std::string instanceLabel(const Setup& setup, const MachiningStep& step) {
    if (step.at.empty() || step.original()) {
        return {};
    }
    if (step.at.size() == 1) {
        return fmt::format("instance {}", step.at.front().number);
    }
    std::string s = "instance ";
    for (std::size_t k = 0; k < step.at.size(); ++k) {
        const OperationFolder* f = findFolder(setup, step.at[k].folder);
        s += fmt::format("{}{} of '{}'", k > 0 ? ", " : "", step.at[k].number,
                         f ? f->name : std::string("?"));
    }
    return s;
}

toolpath::Toolpath stepToolpath(const toolpath::Toolpath& path, const MachiningStep& step) {
    const std::size_t copy = step.copy;
    toolpath::Toolpath out = step.transform.isApprox(Transform3::Identity(), 1e-12)
                                 ? path
                                 : toolpath::transformed(path, step.transform);
    std::erase_if(out.fixtureHits, [&](const toolpath::FixtureHit& h) { return h.copy != copy; });
    for (toolpath::FixtureHit& h : out.fixtureHits) {
        h.copy = 0; // where the copy is now
    }
    return out;
}

std::string patternKey(const Setup& setup, const Operation& op) {
    std::string key;
    for (const OperationFolder* f : enclosingPatterns(setup, op)) {
        key += fmt::format("pattern {}|", dumpJson(patternToJson(*f->pattern)));
    }
    return key;
}

} // namespace ocam::document
