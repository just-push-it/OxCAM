// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Operations that work on the in-process stock before them (DL-0119, #200): one declaration on
// the strategy, one rest group, and generation in setup order on the latest stock.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/ToolpathCache.hpp>
#include <ocam/sim/Simulate.hpp>
#include <ocam/strategies/Common.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;

namespace {

ShapeRef faceAtHeight(const Document& doc, const Uuid& modelId, double height) {
    const cad::Model& model = *doc.model(modelId);
    ShapeRef ref;
    for (const auto& f : cad::findPlanarFaces(model)) {
        if (std::abs(f.height - height) < 1e-6) {
            ref = {modelId, cad::SubShapeType::Face, f.face,
                   cad::signatureOf(model, cad::SubShapeType::Face, f.face)};
        }
    }
    REQUIRE(ref.index > 0);
    return ref;
}

bool sameMaterial(const sim::Stock& a, const sim::Stock& b) {
    const sim::DexelGrid& ga = a.grid(2);
    const sim::DexelGrid& gb = b.grid(2);
    if (ga.nu() != gb.nu() || ga.nv() != gb.nv()) {
        return false;
    }
    for (int j = 0; j < ga.nv(); ++j) {
        for (int i = 0; i < ga.nu(); ++i) {
            if (ga.ray(i, j) != gb.ray(i, j)) {
                return false;
            }
        }
    }
    return true;
}

const strategies::ParamDef* findParam(const strategies::StrategyInfo& info, std::string_view key) {
    return info.find(key);
}

} // namespace

TEST_CASE("every strategy with rest machining declares it, with the same group",
          "[document][rest][strategies]") {
    using strategies::kRestMachiningKey;
    using strategies::kRestMinThicknessKey;
    using strategies::kRestResolutionKey;
    const strategies::StrategyInfo* reference = strategies::findStrategy("contour3d");
    REQUIRE(reference);
    REQUIRE(reference->restMachining);
    std::size_t restCapable = 0;
    for (const strategies::StrategyInfo& info : strategies::strategies()) {
        INFO(info.id);
        const bool offers = findParam(info, kRestMachiningKey) != nullptr ||
                            findParam(info, kRestResolutionKey) != nullptr ||
                            findParam(info, kRestMinThicknessKey) != nullptr;
        // Declared exactly where the group is, so generation, keys and scheduling find it.
        CHECK(info.restMachining == offers);
        if (!offers) {
            CHECK_FALSE(strategies::usesStockBefore(info, Json{{"rest_machining", true}}));
            continue;
        }
        ++restCapable;
        for (const std::string_view key :
             {kRestMachiningKey, kRestResolutionKey, kRestMinThicknessKey}) {
            INFO(key);
            const strategies::ParamDef* d = findParam(info, key);
            const strategies::ParamDef* r = findParam(*reference, key);
            REQUIRE(d);
            CHECK(d->label == r->label);
            CHECK(d->kind == r->kind);
            CHECK(d->min == r->min);
            CHECK(d->max == r->max);
            CHECK(d->onlyWhen.key == r->onlyWhen.key);
            CHECK(d->onlyWhen.values == r->onlyWhen.values);
            CHECK(d->place == r->place);
            // 2D pocketing keeps the thinner rest it has always kept (DL-0119).
            if (key != kRestMinThicknessKey || info.id != "pocket2d") {
                CHECK(d->defaultValue == r->defaultValue);
            }
            if (key != kRestMachiningKey) {
                CHECK(d->help == r->help);
            }
        }
        // The three in a row, as one group.
        const auto at = [&](std::string_view key) {
            for (std::size_t i = 0; i < info.params.size(); ++i) {
                if (info.params[i].key == key) {
                    return i;
                }
            }
            return info.params.size();
        };
        CHECK(at(kRestResolutionKey) == at(kRestMachiningKey) + 1);
        CHECK(at(kRestMinThicknessKey) == at(kRestMachiningKey) + 2);
        // Off by default; on, the operation uses the stock before it.
        CHECK_FALSE(strategies::usesStockBefore(info, Json::object()));
        CHECK(strategies::usesStockBefore(info, Json{{"rest_machining", true}}));
    }
    CHECK(restCapable >= 7); // pocket2d, zlevel_rough and five 3D finishings
}

TEST_CASE("every rest strategy depends on the operations before it when rest is on",
          "[document][rest][strategies]") {
    using namespace fixtures::block_pocket;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid modelId = ::ocam::test::edit(doc).importModel(
        std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step", cancel, progress);
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(modelId);
    const tooling::Tool tool = testing::withPreset(tooling::makeFlatEndMill(1, 6.0, 15.0, 50.0));
    Uuid first;
    ::ocam::test::edit(doc).modify("setup", [&](Project& p) {
        p.tools.tools = {tool};
        Operation face;
        face.name = "Face";
        face.type = "facing";
        face.toolId = tool.id;
        face.presetId = tool.presets.front().id;
        first = face.id;
        p.findSetup(setupId)->operations.push_back(face);
    });
    for (const strategies::StrategyInfo& info : strategies::strategies()) {
        if (!info.restMachining) {
            continue;
        }
        INFO(info.id);
        Operation op;
        op.name = info.id;
        op.type = info.id;
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.parameters = Json{{"rest_machining", true}};
        ::ocam::test::edit(doc).modify(
            "add", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
        const auto key = [&] {
            const Setup& s = *doc.project().findSetup(setupId);
            return toolpathInputKey(doc, s, *doc.project().findOperation(op.id));
        };
        CHECK(dependsOnStockBefore(doc, *doc.project().findSetup(setupId), op));
        const std::string before = key();
        ::ocam::test::edit(doc).modify("face", [&](Project& p) {
            p.findOperation(first)->presetOverrides.axialDepth =
                p.findOperation(first)->presetOverrides.axialDepth.value_or(1.0) + 0.5;
        });
        CHECK(key() != before);
        ::ocam::test::edit(doc).modify("off", [&](Project& p) {
            p.findOperation(op.id)->parameters["rest_machining"] = false;
        });
        CHECK_FALSE(dependsOnStockBefore(doc, *doc.project().findSetup(setupId),
                                         *doc.project().findOperation(op.id)));
        ::ocam::test::edit(doc).modify("remove", [&](Project& p) {
            std::erase_if(p.findSetup(setupId)->operations,
                          [&](const Operation& o) { return o.id == op.id; });
        });
    }
}

TEST_CASE("the second rest operation works on the stock after the first one's new toolpath",
          "[document][rest][resume]") {
    using namespace fixtures::block_pocket;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid modelId = ::ocam::test::edit(doc).importModel(
        std::filesystem::path(OCAM_FIXTURE_DIR) / "block_pocket.step", cancel, progress);
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(modelId);
    const tooling::Tool big = testing::withPreset(tooling::makeFlatEndMill(1, 16.0, 35.0, 60.0));
    const tooling::Tool mid = testing::withPreset(tooling::makeFlatEndMill(2, 10.0, 35.0, 50.0));
    const tooling::Tool small = testing::withPreset(tooling::makeFlatEndMill(3, 4.0, 35.0, 50.0));
    std::vector<Uuid> ids;
    ::ocam::test::edit(doc).modify("setup", [&](Project& p) {
        p.tools.tools = {big, mid, small};
        const ShapeRef floor = faceAtHeight(doc, modelId, kHeight - kPocketDepth);
        auto add = [&](const std::string& name, const tooling::Tool& t, bool rest) {
            Operation op;
            op.name = name;
            op.type = "pocket2d";
            op.toolId = t.id;
            op.presetId = t.presets.front().id;
            op.geometry = {floor};
            op.parameters = Json{{"multiple_step_downs", true}, {"entry", "ramp"}};
            if (rest) {
                op.parameters["rest_machining"] = true;
                op.parameters["rest_resolution"] = 0.2;
            }
            op.presetOverrides = testing::stepDown(5.0);
            p.findSetup(setupId)->operations.push_back(op);
            ids.push_back(op.id);
        };
        add("Rough", big, false);
        add("Rest 10", mid, true);
        add("Rest 4", small, true);
    });
    // Generated the way the CLI, the agent and Python do: the setup's operations in order.
    const auto generateSetup = [&] {
        std::vector<std::shared_ptr<const toolpath::Toolpath>> out;
        const Setup& setup = *doc.project().findSetup(setupId);
        for (const Operation& op : setup.operations) {
            out.push_back(cachedToolpath(doc, setup, op, cancel, progress));
        }
        return out;
    };
    const auto stockBefore = [&](const Uuid& id) {
        const Setup& setup = *doc.project().findSetup(setupId);
        const Operation& op = *doc.project().findOperation(id);
        return stockBeforeOperation(doc, setup, id, 0.2, cancel, progress, operationFrame(op));
    };
    const auto firstRun = generateSetup();
    // The roughing changes: both rest operations are generated again, the second on the stock
    // the first one's new toolpath leaves.
    ::ocam::test::edit(doc).modify(
        "rough", [&](Project& p) { p.findOperation(ids[0])->presetOverrides.radialDepth = 6.0; });
    const auto secondRun = generateSetup();
    CHECK(secondRun[1] != firstRun[1]);
    CHECK(secondRun[2] != firstRun[2]);
    const StockBefore beforeLast = stockBefore(ids[2]);
    CHECK(beforeLast.resumed == 2); // the stock the first rest operation's generation left
    // What the first rest operation's new toolpath cuts is gone from it.
    sim::Stock expected = stockBefore(ids[1]).stock;
    const Setup& setup = *doc.project().findSetup(setupId);
    sim::SimulateOptions noCollisions;
    noCollisions.checkCollisions = false;
    sim::simulateToolpath(expected, sim::ToolShape::fromTool(mid, nullptr), *secondRun[1],
                          noCollisions, &cancel);
    CHECK(sameMaterial(beforeLast.stock, expected));
    // And the toolpaths are those of a generation from nothing.
    doc.toolpathCache().clear();
    const Operation& last = *doc.project().findOperation(ids[2]);
    CHECK(toolpath::toJson(*secondRun[2]) ==
          toolpath::toJson(generateToolpath(doc, setup, last, cancel, progress)));
}
