// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "JawSets.hpp"

namespace ocam::gui {

std::pair<ocam::document::WorkholdingTemplate, ocam::document::WorkholdingTemplate>
testJawSets(ocam::document::WorkholdingTemplate& chuck) {
    namespace doc = ocam::document;
    const auto typed = [](const char* name, const ocam::Vec3& at, const ocam::Vec3& dir,
                          const char* member = "") {
        doc::WorkholdingDatum d;
        d.name = name;
        d.kind = doc::DatumKind::Typed;
        d.member = member;
        d.point = at;
        d.direction = dir;
        return d;
    };
    chuck.datums.push_back(typed("Jaw seat", {50, 0, 100}, ocam::Vec3::UnitZ(), "Jaw 1"));
    chuck.jawMount = doc::JawMount{"Test jaws", "Jaw seat"};
    for (doc::WorkholdingPart& part : chuck.parts) {
        part.topJaw = !part.member.empty();
    }
    doc::WorkholdingPart jaw = chuck.parts[1];
    jaw.member.clear();
    jaw.topJaw = false;
    doc::WorkholdingTemplate hard;
    hard.name = "Step jaws (test)";
    hard.parts = {jaw};
    hard.datums = {typed("Seat", {47.5, 0, 60}, ocam::Vec3::UnitZ()),
                   typed("Grip", {25, 0, 80}, -ocam::Vec3::UnitX()),
                   typed("Stop", {30, 0, 70}, ocam::Vec3::UnitZ()),
                   typed("Front", {47.5, 0, 100}, ocam::Vec3::UnitZ())};
    // Two ways on, as a vise's holdings: the step grips an outside diameter one way and, the jaw
    // turned round on its seat, an inside one the other.
    hard.jawSet =
        doc::JawSet{"Test jaws",
                    doc::JawSet::Kind::Hard,
                    "Front",
                    {{"OD", "Seat", -ocam::Vec3::UnitX(), {{"Inner", "Grip", "Stop"}}},
                     {"Reversed (ID)", "Seat", ocam::Vec3::UnitX(), {{"Inner", "Grip", "Stop"}}}}};
    doc::WorkholdingTemplate soft = hard;
    soft.id = ocam::Uuid::generate();
    soft.name = "Soft jaws (test)";
    soft.jawSet->kind = doc::JawSet::Kind::Soft;
    soft.jawSet->options = {{"Normal", "Seat", -ocam::Vec3::UnitX(), {{"Clamp", "Grip", "Stop"}}}};
    return {hard, soft};
}

} // namespace ocam::gui
