// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A setup's soft jaws (DL-0145): what they would be cut from now, their files, and whether the
// ones the setup has are still that. The solids are SoftJawSolids.cpp's.

#include "ocam/document/SoftJaws.hpp"

#include "ocam/document/Document.hpp"
#include "ocam/document/PostSetup.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Sha256.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

namespace ocam::document {
namespace {

constexpr double kSamePlace = 1e-4; ///< Two places nearer than this are one [mm].

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

Frame frameOf(const Transform3& t) {
    return Frame{t.translation(), t.linear().col(0), t.linear().col(2)}.normalized();
}

bool near(double a, double b) {
    return std::abs(a - b) <= 1e-6;
}

bool near(const Frame& a, const Frame& b) {
    return (a.origin - b.origin).norm() <= kSamePlace && (a.xAxis - b.xAxis).norm() <= 1e-6 &&
           (a.zAxis - b.zAxis).norm() <= 1e-6;
}

/// Where the jaws hold the part, its coordinates turned by `turn` onto theirs: the middle of what
/// is up to `grip` above its lowest point, seen from above, and that lowest point. Worked out
/// once per file, turn and depth.
Vec3 heldMiddle(const std::string& sha256, const cad::Model& model, const Mat3& turn, double grip) {
    static std::mutex lock;
    static std::map<std::string, Vec3> known;
    std::string key = fmt::format("{}|{:.9g}", sha256, grip);
    for (const double v : turn.reshaped()) {
        key += fmt::format("|{:.9f}", v + 0.0);
    }
    const std::lock_guard<std::mutex> guard(lock);
    if (const auto it = known.find(key); it != known.end()) {
        return it->second;
    }
    Transform3 turned = Transform3::Identity();
    turned.linear() = turn;
    const cad::Model upright = cad::transformed(model, turned);
    const double low = upright.info().bounds.min.z();
    const geom3d::Aabb3 held = boundsBelow(upright, low + grip);
    if (held.isEmpty()) {
        throw userError("the grip depth must be more than 0 for soft jaws");
    }
    const Vec3 middle(0.5 * (held.min.x() + held.max.x()), 0.5 * (held.min.y() + held.max.y()),
                      low);
    known.emplace(std::move(key), middle);
    return middle;
}

/// Refuses jaws that go along the part, or up or down it, as they close by the clearance from
/// `open`, where they are cut: the pocket has room only for a jaw that comes straight in.
void closesSquare(const WorkholdingTemplate& w, const StockHolding& h, const SetupWorkholding& sw,
                  const SoftJawsSpec& spec, const WorkholdingPose& open, LengthUnit unit) {
    const auto jaws = softJawParts(w, h);
    const WorkholdingPose closed = poseInJaws(w, h, sw.travel, spec.gap - 2.0 * spec.clearance);
    for (const PosedPart& part : open.parts) {
        if (!(jaws[0] && part.id == jaws[0]->id) && !(jaws[1] && part.id == jaws[1]->id)) {
            continue;
        }
        for (const PosedPart& in : closed.parts) {
            if (in.id != part.id) {
                continue;
            }
            const Vec3 by = in.toWcs.translation() - part.toWcs.translation();
            if (std::abs(by.y()) > 0.01) {
                throw userError(fmt::format(
                    "'{}' slides {} along the jaws as it closes by the clearance, so its pocket "
                    "would cut into the part: make its travel square to the jaws in the "
                    "workholding library, or set the soft jaws' clearance to 0",
                    part.name, lengthText(std::abs(by.y()), unit)));
            }
            if (std::abs(by.z()) > 0.01) {
                throw userError(fmt::format(
                    "'{}' goes {} {} as it closes by the clearance, so the part would not sit on "
                    "its floor: make its travel level with the jaw tops in the workholding "
                    "library, or set the soft jaws' clearance to 0",
                    part.name, by.z() > 0.0 ? "up" : "down", lengthText(std::abs(by.z()), unit)));
            }
        }
    }
}

} // namespace

bool hasSoftJaws(const WorkholdingTemplate& w, const StockHolding& h) {
    return w.softJaws && h.kind == HoldingKind::Jaws;
}

SoftJaws startingSoftJaws(const WorkholdingTemplate& w, LengthUnit unit) {
    SoftJaws s;
    s.gap = w.softJawGap.value_or(unit == LengthUnit::Inch ? 3.175 : 3.0);
    s.clearance = w.softJawClearance;
    s.relief = w.softJawRelief;
    return s;
}

void startSoftJaws(const SetupWorkholding* before, SetupWorkholding& placement) {
    if (!before || before->templateId != placement.templateId) {
        placement.softJaws.reset(); // another vise's jaws
        placement.cutsJaws.reset();
    }
}

void settleSoftJaws(Project& project) {
    const auto isJaws = [&](const Uuid& id) {
        const ModelEntry* m = project.findModel(id);
        return m && m->softJaws;
    };
    for (ModelEntry& m : project.models) {
        if (m.softJaws && m.softJaws->blanksModel && !project.findModel(*m.softJaws->blanksModel)) {
            m.softJaws->blanksModel.reset();
        }
    }
    for (Setup& s : project.setups) {
        if (!s.workholding) {
            continue;
        }
        SetupWorkholding& sw = *s.workholding;
        const WorkholdingTemplate* w = project.findWorkholding(sw.templateId);
        const StockHolding* h = w ? holdingUsed(*w, sw) : nullptr;
        if (!h) {
            continue; // said where it is placed
        }
        const bool soft = hasSoftJaws(*w, *h);
        if (sw.cutsJaws && (!soft || !isJaws(*sw.cutsJaws))) {
            sw.cutsJaws.reset();
        }
        if (!soft || sw.cutsJaws) {
            sw.softJaws.reset();
            continue;
        }
        if (!sw.softJaws) {
            sw.softJaws = startingSoftJaws(*w, project.displayUnit);
        }
        if (sw.softJaws->model && !isJaws(*sw.softJaws->model)) {
            sw.softJaws->model.reset();
        }
        if (sw.softJaws->blanks && !project.findModel(*sw.softJaws->blanks)) {
            sw.softJaws->blanks.reset();
        }
        if (sw.softJaws->cutIn && !project.findSetup(*sw.softJaws->cutIn)) {
            sw.softJaws->cutIn.reset();
        }
    }
}

SoftJawsSpec softJawsWanted(const Document& doc, const Setup& setup) {
    const Project& p = doc.project();
    if (const Setup* source = workholdingSource(p, setup)) {
        throw userError(fmt::format("setup '{}' keeps the workholding of setup '{}': generate the "
                                    "soft jaws there",
                                    setup.name, source->name));
    }
    const WorkholdingTemplate* w =
        setup.workholding ? p.findWorkholding(setup.workholding->templateId) : nullptr;
    const StockHolding* h = w ? holdingUsed(*w, *setup.workholding) : nullptr;
    if (!h || !hasSoftJaws(*w, *h)) {
        throw userError(fmt::format("setup '{}' has no vise with soft jaws", setup.name));
    }
    const SetupWorkholding& sw = *setup.workholding;
    if (sw.cutsJaws) {
        throw userError(fmt::format("setup '{}' cuts the soft jaws: generate them in the setup "
                                    "that holds the part",
                                    setup.name));
    }
    const ModelEntry* part = setup.modelId ? p.findModel(*setup.modelId) : nullptr;
    const cad::Model* model = part ? doc.modelData(part->sha256) : nullptr;
    if (!model) {
        throw userError(fmt::format("choose the part of setup '{}' first", setup.name));
    }
    const SoftJaws set = sw.softJaws.value_or(startingSoftJaws(*w, p.displayUnit));

    SoftJawsSpec spec;
    spec.part = part->sha256;
    spec.gap = set.gap;
    spec.clearance = set.clearance;
    spec.relief = set.relief;
    spec.setupWcs = setup.wcs;
    for (const SoftJawStop& stop : set.stops) {
        if (stop.modelId != part->id || stop.type != cad::SubShapeType::Face) {
            throw userError("a stop is picked on another part than the setup's: pick it again");
        }
        const auto face = cad::matchSubShape(*model, stop.type, stop.signature, stop.index);
        if (!face) {
            throw userError(fmt::format(
                "the stop on face {} is no longer on the part: pick it again", stop.index));
        }
        spec.stops.push_back(*face);
        if (stop.keepSolid) {
            spec.solidStops.push_back(*face);
        }
    }
    for (std::vector<int>* faces : {&spec.stops, &spec.solidStops}) {
        std::sort(faces->begin(), faces->end());
        faces->erase(std::unique(faces->begin(), faces->end()), faces->end());
    }
    spec.flat = set.flat;
    if (spec.flat || !spec.stops.empty()) {
        const std::optional<int> fixed = fixedSoftJaw(*w, *h);
        if (spec.flat && !fixed) {
            throw userError(fmt::format("both jaws of '{}' move, and both set the part: choose "
                                        "Part shape for the moving jaw",
                                        w->name));
        }
        if (!spec.solidStops.empty() && !fixed) {
            // Here, not only as they are cut: the vise may have changed since they were.
            throw SoftJawStopError(
                fmt::format("the jaw cannot stay solid at Face {}, because both jaws of '{}' move "
                            "and each pulls straight back past the part",
                            spec.solidStops.front(), w->name),
                spec.solidStops.front());
        }
        spec.fixed = fixed.value_or(0);
    }

    // The jaws' axes in the project, as the setup turns the vise about the part.
    const Mat3 turn = stockAxesOf(setup) * holdingFrame(sw.up) *
                      Eigen::AngleAxisd(degToRad(static_cast<double>(sw.rotation)), Vec3::UnitZ())
                          .toRotationMatrix();
    const double grip = gripDepthInUse(*w, *h, sw);
    if (!(grip > 0.0)) {
        throw userError("the grip depth must be more than 0 for soft jaws");
    }
    Transform3 partAt = Transform3::Identity();
    partAt.linear() = turn.transpose() * part->placement.toParent().linear();
    const Vec3 middle = heldMiddle(part->sha256, *model, partAt.linear(), grip);
    partAt.translation() = Vec3(-middle.x(), sw.shift - middle.y(), -middle.z() - grip);
    spec.partAt = frameOf(partAt);

    const WorkholdingPose open = poseInJaws(*w, *h, sw.travel, spec.gap);
    if (open.outOfReach) {
        const auto [low, high] = std::minmax(open.outOfReach->from, open.outOfReach->to);
        for (const WorkholdingMember& m : w->members) {
            const auto t = sw.travel.find(m.name);
            // The jaws reach: another member is set past its range.
            if (spec.gap > low - 1e-6 && spec.gap < high + 1e-6 && t != sw.travel.end() &&
                (t->second < m.minTravel - 1e-6 || t->second > m.maxTravel + 1e-6)) {
                throw userError(
                    fmt::format("'{}' of '{}' is set to travel {}, outside its range of {} to {}",
                                m.name, w->name, lengthText(t->second, p.displayUnit),
                                lengthText(m.minTravel, p.displayUnit),
                                lengthText(m.maxTravel, p.displayUnit)));
            }
        }
        throw userError(reachMessage(*open.outOfReach, p.displayUnit));
    }
    if (spec.gap > 2.0 * spec.clearance) {
        const WorkholdingPose closed =
            poseInJaws(*w, *h, sw.travel, spec.gap - 2.0 * spec.clearance);
        if (closed.outOfReach) {
            throw userError(reachMessage(*closed.outOfReach, p.displayUnit));
        }
    }
    const auto jaws = softJawParts(*w, *h);
    closesSquare(*w, *h, sw, spec, open, p.displayUnit);
    for (std::size_t j = 0; j < 2; ++j) {
        for (const PosedPart& posed : open.parts) {
            if (jaws[j] && posed.id == jaws[j]->id) {
                spec.blanks[j] = {posed.sha256, softJawSolid(doc, *w, j == 0 ? h->faceA : h->faceB),
                                  frameOf(posed.toWcs)};
            }
        }
        if (spec.blanks[j].sha256.empty()) {
            throw userError("soft jaws need each jaw face picked on that jaw");
        }
    }
    return spec;
}

bool sameSoftJaws(const SoftJawsSpec& a, const SoftJawsSpec& b) {
    const auto sameBlank = [](const SoftJawsSpec::Blank& x, const SoftJawsSpec::Blank& y) {
        return x.sha256 == y.sha256 && x.solid == y.solid && near(x.at, y.at);
    };
    return a.part == b.part && near(a.partAt, b.partAt) && sameBlank(a.blanks[0], b.blanks[0]) &&
           sameBlank(a.blanks[1], b.blanks[1]) && near(a.gap, b.gap) &&
           near(a.clearance, b.clearance) && near(a.relief, b.relief) && a.stops == b.stops &&
           a.solidStops == b.solidStops && a.flat == b.flat && a.fixed == b.fixed;
}

bool softJawsOutOfDate(const Document& doc, const Setup& setup) {
    const Project& p = doc.project();
    if (const Setup* source = workholdingSource(p, setup)) {
        return softJawsOutOfDate(doc, *source);
    }
    if (!setup.workholding) {
        return false;
    }
    const SetupWorkholding& sw = *setup.workholding;
    if (sw.cutsJaws) {
        // As the setup that holds the part in them has it.
        return std::any_of(p.setups.begin(), p.setups.end(), [&](const Setup& s) {
            return s.workholding && s.workholding->softJaws && !workholdingSource(p, s) &&
                   s.workholding->softJaws->model == sw.cutsJaws && softJawsOutOfDate(doc, s);
        });
    }
    const ModelEntry* jaws =
        sw.softJaws && sw.softJaws->model ? p.findModel(*sw.softJaws->model) : nullptr;
    if (!jaws || !jaws->softJaws) {
        return false;
    }
    try {
        return !sameSoftJaws(*jaws->softJaws, softJawsWanted(doc, setup));
    } catch (const Error&) {
        return true; // not what they were cut from any more
    }
}

bool softJawsModelOutOfDate(const Document& doc, const Uuid& model) {
    const Project& p = doc.project();
    return std::any_of(p.setups.begin(), p.setups.end(), [&](const Setup& s) {
        if (!s.workholding || !s.workholding->softJaws || !s.workholding->softJaws->model) {
            return false;
        }
        const ModelEntry* jaws = p.findModel(*s.workholding->softJaws->model);
        return jaws && jaws->softJaws &&
               (jaws->id == model || jaws->softJaws->blanksModel == model) &&
               softJawsOutOfDate(doc, s);
    });
}

SoftJawFiles makeSoftJaws(const Document& doc, const Setup& setup, CancelToken& cancel,
                          ProgressSink& progress) {
    SoftJawFiles out;
    out.spec = softJawsWanted(doc, setup);
    const Project& p = doc.project();
    const WorkholdingTemplate& w = *p.findWorkholding(setup.workholding->templateId);
    const StockHolding& h = *holdingUsed(w, *setup.workholding);
    const auto parts = softJawParts(w, h);
    // The rest of the vise where the jaws are cut, without what is kept out of the checks.
    const WorkholdingPose vise = poseInJaws(w, h, setup.workholding->travel, out.spec.gap);
    std::string others;
    for (const PosedPart& part : vise.parts) {
        others += fmt::format("{}|{}", part.sha256, part.collides);
        for (const double v : part.toWcs.matrix().reshaped()) {
            others += fmt::format("|{:.6f}", v + 0.0);
        }
    }
    // The last ones made are kept: a window makes them on a worker, then runs the command.
    static std::mutex lock;
    static std::optional<SoftJawFiles> last;
    static std::string lastOthers;
    {
        const std::lock_guard<std::mutex> guard(lock);
        if (last && lastOthers == others && sameSoftJaws(last->spec, out.spec)) {
            out.jaws = last->jaws;
            out.blanks = last->blanks;
            cancel.throwIfCancelled();
            return out;
        }
    }
    SoftJawBlanks in;
    in.part = cad::transformed(*doc.modelData(out.spec.part), out.spec.partAt.toParent());
    for (std::size_t j = 0; j < 2; ++j) {
        const cad::Model* blank = doc.modelData(out.spec.blanks[j].sha256);
        if (!blank) {
            throw userError(fmt::format("the model of '{}' is not loaded", parts[j]->name));
        }
        const int solid = out.spec.blanks[j].solid;
        in.blanks[j] = cad::transformed(
            solid > 0 ? cad::solidsOf(*blank).at(static_cast<std::size_t>(solid - 1)) : *blank,
            out.spec.blanks[j].at.toParent());
        in.names[j] = solid > 0 ? fmt::format("the jaw of '{}'", parts[j]->name)
                                : fmt::format("'{}'", parts[j]->name);
    }
    for (const PosedPart& part : vise.parts) {
        const cad::Model* model = part.collides ? doc.modelData(part.sha256) : nullptr;
        if (!model) {
            continue;
        }
        const std::vector<cad::Model> solids = cad::solidsOf(*model);
        for (std::size_t k = 0; k < solids.size(); ++k) {
            const bool isJaw = [&] {
                for (std::size_t j = 0; j < 2; ++j) {
                    const int solid = out.spec.blanks[j].solid;
                    if (part.id == parts[j]->id &&
                        (solid == 0 || solid == static_cast<int>(k) + 1)) {
                        return true;
                    }
                }
                return false;
            }();
            if (!isJaw) {
                in.others.push_back(cad::transformed(solids[k], part.toWcs));
            }
        }
    }
    in.stops = out.spec.stops;
    in.solidStops = out.spec.solidStops;
    in.bothMove = !fixedSoftJaw(w, h);
    in.flat = out.spec.flat;
    in.fixed = static_cast<std::size_t>(out.spec.fixed);
    in.partHeldAt = [&](double grip) {
        Setup held = setup;
        held.workholding->gripDepth = grip;
        const SoftJawsSpec spec = softJawsWanted(doc, held);
        return cad::transformed(*doc.modelData(spec.part), spec.partAt.toParent());
    };
    const std::array<cad::Model, 2> jaws = cutSoftJaws(
        in, out.spec.gap, out.spec.clearance, out.spec.relief, p.displayUnit, cancel, progress);
    // Each read back from its file, so its faces are numbered as when the project is opened again.
    const auto file = [&](const char* name, const cad::Model& model) {
        ImportedModel m;
        m.name = name;
        m.bytes = model.exportStepData();
        m.sha256 = sha256Hex(m.bytes);
        NullProgress quiet;
        m.model = cad::Model::importStepData(m.bytes, name, cancel, quiet);
        return m;
    };
    out.jaws = file("Soft jaws", cad::compound({jaws[0], jaws[1]}));
    out.blanks = file("Soft jaw blanks", cad::compound({in.blanks[0], in.blanks[1]}));
    const std::lock_guard<std::mutex> guard(lock);
    last = out;
    lastOthers = others;
    return out;
}

Frame softJawsPlacement(const Document& doc, const Setup& setup, const SoftJawsSpec& spec) {
    const Project& p = doc.project();
    const SetupWorkholding& sw = *setup.workholding;
    const WorkholdingTemplate& w = *p.findWorkholding(sw.templateId);
    const StockHolding& h = *holdingUsed(w, sw);
    // The vise's body stays where it is when its jaws close from the gap onto the part.
    const Transform3 holding =
        poseInJaws(w, h, sw.travel, spec.gap - 2.0 * spec.clearance).templateToWcs;
    const Transform3 cutting = poseInJaws(w, h, sw.travel, spec.gap).templateToWcs;
    return frameOf(p.findModel(*setup.modelId)->placement.toParent() *
                   spec.partAt.toParent().inverse() * holding * cutting.inverse());
}

} // namespace ocam::document
