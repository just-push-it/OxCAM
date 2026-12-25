// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Stock and origins of a part whose own axes are turned from its stock's (#554): measured on the
// part, not on the box round it; the same as before where the axes line up; the stock a project
// stores, and that of projects saved when it was measured too large (DL-0143).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/cad/Tessellation.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <functional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using namespace ocam::fixtures;
using Catch::Matchers::WithinAbs;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);

bool near(const Vec3& a, const Vec3& b, double tol = 1e-6) {
    return (a - b).norm() < tol;
}

/// The angled plate's length, width and up (columns), and its middle at its bottom.
Mat3 plateAxes() {
    return Eigen::AngleAxisd(angled_plate::kAngle, Vec3::UnitZ()).toRotationMatrix();
}
const Vec3 kPlateMiddle(angled_plate::kCenterX, angled_plate::kCenterY, 0);

struct Made {
    Document doc;
    Uuid part;
    Uuid setup;
};

/// A setup on a fixture model with its stock and its WCS along `axes`.
Made setupAlong(const char* file, const Mat3& axes) {
    CancelToken cancel;
    NullProgress progress;
    Made m;
    m.part = ::ocam::test::edit(m.doc).importModel(kFixtures / file, cancel, progress);
    m.setup = ::ocam::test::edit(m.doc).addSetup(m.part);
    ::ocam::test::edit(m.doc).modify("axes", [&](Project& p) {
        Setup& s = *p.findSetup(m.setup);
        s.stockAxes = StockAxes{axes.col(0), axes.col(2), std::nullopt};
        s.orientation.reset();
        s.wcs.xAxis = axes.col(0);
        s.wcs.zAxis = axes.col(2);
    });
    return m;
}

void setStock(Made& m, const Stock& stock) {
    ::ocam::test::edit(m.doc).modify("stock",
                                     [&](Project& p) { p.findSetup(m.setup)->stock = stock; });
}

Stock sized(StockKind kind, StockSize size, int axis = 2) {
    Stock s;
    s.kind = kind;
    s.size = size;
    s.axis = axis;
    s.offsetSide = 3.0;
    s.offsetTop = 1.0;
    s.offsetBottom = 2.0;
    return s;
}

/// The bounds the corners of the model's own box have along `axes`: how a turned part was measured.
geom3d::Aabb3 cornerBounds(const Document& doc, const Uuid& id, const Mat3& axes) {
    const geom3d::Aabb3 own = doc.model(id)->info().bounds;
    const Transform3 placed = doc.project().findModel(id)->placement.toParent();
    geom3d::Aabb3 b;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner((i & 1) ? own.max.x() : own.min.x(), (i & 2) ? own.max.y() : own.min.y(),
                          (i & 4) ? own.max.z() : own.min.z());
        b.extend(axes.transpose() * (placed * corner));
    }
    return b;
}

} // namespace

TEST_CASE("stock along a part drawn at an angle fits the part", "[document][stock][turned]") {
    using namespace angled_plate;
    const Mat3 axes = plateAxes();
    Made m = setupAlong("angled_plate.step", axes);

    SECTION("box, with offsets and rounded up") {
        Stock s = sized(StockKind::Box, StockSize::OffsetFromPart);
        s.roundTo = 5.0;
        setStock(m, s);
        const auto stock = m.doc.stockShape(m.setup);
        REQUIRE(stock);
        // 96 x 32 x 15 rounded up.
        CHECK(near(stock->box.size(), Vec3(100, 35, 15)));
        const auto beyond = stockAroundPart(
            m.doc.project(), *m.doc.project().findSetup(m.setup),
            [&](const Uuid& id, const Mat3& along) { return m.doc.modelBounds(id, along); });
        REQUIRE(beyond);
        CHECK_THAT((*beyond)[0][0], WithinAbs(5.0, 1e-6));
        CHECK_THAT((*beyond)[0][1], WithinAbs(5.0, 1e-6));
        CHECK_THAT((*beyond)[1][0], WithinAbs(4.5, 1e-6));
        CHECK_THAT((*beyond)[1][1], WithinAbs(4.5, 1e-6));
        // Its corner carries the WCS origin.
        CHECK(near(m.doc.project().findSetup(m.setup)->wcs.origin,
                   kPlateMiddle + axes * Vec3(-50, -17.5, 13)));
    }
    SECTION("round, along the part and across it") {
        setStock(m, sized(StockKind::Cylinder, StockSize::OffsetFromPart, 0));
        auto stock = m.doc.stockShape(m.setup);
        REQUIRE(stock);
        CHECK_THAT(stock->diameter,
                   WithinAbs(2 * (std::hypot(kWidth / 2, kThickness / 2) + 3), 1e-6));
        CHECK_THAT(stock->length, WithinAbs(kLength + 3, 1e-6));
        CHECK(near(stock->axis, axes.col(0)));
        CHECK(near(stock->base, kPlateMiddle + axes * Vec3(-kLength / 2 - 2, 0, kThickness / 2)));

        setStock(m, sized(StockKind::Cylinder, StockSize::OffsetFromPart, 2));
        stock = m.doc.stockShape(m.setup);
        REQUIRE(stock);
        // Its round ends are measured on the mesh.
        CHECK_THAT(stock->diameter, WithinAbs(kLength + 6, 0.02));
        CHECK_THAT(stock->length, WithinAbs(kThickness + 3, 1e-6));
    }
    SECTION("hex") {
        Stock s = sized(StockKind::Hex, StockSize::Part, 0);
        s.flats = 2;
        setStock(m, s);
        const auto stock = m.doc.stockShape(m.setup);
        REQUIRE(stock);
        // Its flats face the plate's thickness; the plate's edges reach the flats beside them.
        const double half = std::max(kThickness / 2, std::cos(kPi / 6) * kWidth / 2 +
                                                         std::sin(kPi / 6) * kThickness / 2);
        CHECK_THAT(stock->diameter, WithinAbs(2 * half, 0.021)); // and the mesh's deflection
        CHECK(stock->diameter >= 2 * half - 1e-9);
        CHECK_THAT(stock->length, WithinAbs(kLength, 1e-6));
        // Without the part's reach it is measured across each pair of flats.
        const auto measured = workOutStock(
            m.doc.project(), *m.doc.project().findSetup(m.setup),
            [&](const Uuid& id, const Mat3& along) { return m.doc.modelBounds(id, along); });
        REQUIRE(measured);
        CHECK_THAT(measured->diameter, WithinAbs(2 * half, 1e-6));
    }
    SECTION("fixed size, from the part's side and centred on it") {
        Stock s = sized(StockKind::Box, StockSize::Fixed);
        s.boxSize = Vec3(110, 40, 20);
        s.position = {StockPosition{StockSide::Min, 2.0}, StockPosition{StockSide::Centre, 0.0},
                      StockPosition{StockSide::Max, 1.0}};
        setStock(m, s);
        const auto stock = m.doc.stockShape(m.setup);
        REQUIRE(stock);
        const Vec3 middle = axes.transpose() * kPlateMiddle;
        CHECK(near(stock->box.min, middle + Vec3(-kLength / 2 - 2, -20, kThickness + 1 - 20)));
        CHECK(near(stock->box.max, middle + Vec3(-kLength / 2 + 108, 20, kThickness + 1)));
    }
}

TEST_CASE("an origin on the box of a part drawn at an angle", "[document][wcs][turned]") {
    using namespace angled_plate;
    const Mat3 axes = plateAxes();
    Made m = setupAlong("angled_plate.step", axes);
    for (const std::array<int, 3>& at :
         {std::array<int, 3>{0, 0, 2}, std::array<int, 3>{2, 1, 0}, std::array<int, 3>{1, 1, 1}}) {
        ::ocam::test::edit(m.doc).modify("origin", [&](Project& p) {
            WcsOrigin o;
            o.from = OriginFrom::PartBox;
            o.box = at;
            p.findSetup(m.setup)->originFrom = o;
        });
        const Vec3 along((at[0] - 1) * kLength / 2, (at[1] - 1) * kWidth / 2,
                         at[2] * kThickness / 2);
        CHECK(near(m.doc.project().findSetup(m.setup)->wcs.origin, kPlateMiddle + axes * along));
    }
}

TEST_CASE("no part sticks out of the stock sized from it", "[document][stock][turned]") {
    std::mt19937 random(554);
    const auto next = [&] {
        return 2.0 * static_cast<double>(random()) / 4294967296.0 - 1.0;
    };
    for (const char* file : {"angled_plate.step", "bumpy_cap.step", "dome.step", "flange.step"}) {
        Made m = setupAlong(file, Mat3::Identity());
        const std::vector<Vec3> points =
            cad::tessellate(*m.doc.model(m.part), {0.002, 0.1}).vertices;
        for (int i = 0; i < 25; ++i) {
            const Mat3 axes =
                Eigen::Quaterniond(next(), next(), next(), next()).normalized().toRotationMatrix();
            Project p = m.doc.project();
            p.models.front().placement =
                rotatedPlacement(Frame{Vec3(10 * next(), 5, -7), Vec3::UnitX(), Vec3::UnitZ()},
                                 Vec3(0.3, next(), 1).normalized(), next(), Vec3::Zero());
            p.setups.front().stockAxes = StockAxes{axes.col(0), axes.col(2), std::nullopt};
            p.setups.front().stock = sized(StockKind::Box, StockSize::Part);
            p.setups.front().workedOut.reset();
            const Transform3 placed = p.models.front().placement.toParent();
            ::ocam::test::edit(m.doc).putProject(p);
            const auto box = m.doc.stockShape(m.setup);
            REQUIRE(box);
            double out = 0.0;
            for (const Vec3& v : points) {
                const Vec3 at = box->axes.transpose() * (placed * v);
                out =
                    std::max({out, (box->box.min - at).maxCoeff(), (at - box->box.max).maxCoeff()});
            }
            CAPTURE(file, i, out);
            CHECK(out < 1e-6);
            // And it is no larger than the box measured round the part's own box.
            const geom3d::Aabb3 corners = cornerBounds(m.doc, m.part, box->axes);
            CHECK((box->box.size() - corners.size()).maxCoeff() < 1e-6);
        }
    }
}

TEST_CASE("bounds along the model's own axes stay to the last bit", "[document][stock][turned]") {
    Made m = setupAlong("angled_plate.step", Mat3::Identity());
    std::vector<Mat3> along;
    for (int x = 0; x < 4; ++x) {
        for (int y = 0; y < 4; ++y) {
            along.push_back((Eigen::AngleAxisd(x * kPi / 2, Vec3::UnitX()) *
                             Eigen::AngleAxisd(y * kPi / 2, Vec3::UnitY()))
                                .toRotationMatrix());
        }
    }
    for (const Mat3& placed : along) {
        ::ocam::test::edit(m.doc).modify("place", [&](Project& p) {
            p.models.front().placement = Frame{Vec3(3, -4, 5.5), placed.col(0), placed.col(2)};
        });
        for (const Mat3& axes : along) {
            CHECK(m.doc.modelBounds(m.part, axes) == cornerBounds(m.doc, m.part, axes));
        }
    }
    // Turned about Z only: its height is its own box's.
    const Mat3 turned = plateAxes();
    ::ocam::test::edit(m.doc).modify("place",
                                     [&](Project& p) { p.models.front().placement = Frame{}; });
    const auto b = m.doc.modelBounds(m.part, turned);
    REQUIRE(b);
    CHECK(b->min.z() == cornerBounds(m.doc, m.part, turned).min.z());
    CHECK(b->max.z() == cornerBounds(m.doc, m.part, turned).max.z());
}

TEST_CASE("a project from before 0.6 keeps its stock until what it is made from changes",
          "[document][stock][turned][io]") {
    // Saved by builds of project versions 9 and 11 (never regenerate them): the angled plate, its
    // stock 3 mm round it along its long edge and rounded up to 5, measured on the box round its
    // own box. Neither has it stored.
    const char* const version = GENERATE("project-v9", "project-v11");
    CAPTURE(version);
    const std::filesystem::path file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures" / version / "turned_stock.ocam";
    const Mat3 axes = plateAxes();
    const Json saved = parseJson(readArchive(readFileBytes(file), "v9").projectJson, "v9");
    CHECK_FALSE(saved.at("setups").at(0).contains("worked_out_stock"));
    const Json& at = saved.at("setups").at(0).at("wcs").at("origin");
    const Vec3 origin(at.at(0).get<double>(), at.at(1).get<double>(), at.at(2).get<double>());

    Document doc = Document::open(file);
    const Project opened = doc.project();
    const Uuid id = opened.setups.front().id;
    const auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(id);
    };
    const auto keepsStock = [&] {
        CHECK(setup().wcs.origin == origin);
        CHECK(doc.stockShape(id)->box == opened.setups.front().workedOut->shape->box);
    };
    const auto edit = [&](const char* label, const std::function<void(Setup&)>& change) {
        ::ocam::test::edit(doc).modify(label, [&](Project& p) { change(*p.findSetup(id)); });
    };
    CHECK(doc.openNotes().empty());
    CHECK_FALSE(doc.isModified());
    keepsStock();
    CHECK(near(doc.stockShape(id)->box.size(), Vec3(110, 100, 15)));
    CHECK(near(axes.transpose() * origin,
               (doc.stockShape(id)->box.min.cwiseProduct(Vec3(1, 1, 0)) + Vec3(0, 0, 15))));

    SECTION("edits of other things change neither the stock nor the origin") {
        edit("operation", [](Setup& s) {
            s.operations.front().name = "Top";
            s.operations.front().parameters["stock_to_leave"] = 0.2;
        });
        edit("name", [](Setup& s) { s.name = "First side"; });
        edit("fixtures", [](Setup& s) { s.fixtureClearance = 2.5; });
        edit("heights", [](Setup& s) { s.clearanceHeight = 20.0; });
        ::ocam::test::edit(doc).modify("tool", [](Project& p) {
            p.tools.tools.front().mill.flutes += 1;
            p.notes = "a note";
        });
        keepsStock();
        // Nor does saving it and opening it again.
        const std::filesystem::path copy =
            std::filesystem::temp_directory_path() / (Uuid::generate().toString() + ".ocam");
        doc.save(copy);
        CHECK(Document::open(copy).project() == doc.project());
        std::filesystem::remove(copy);
    }
    SECTION("a stock setting gives the right stock with the origin on it, in one undo step") {
        const std::vector<std::pair<const char*, std::function<void(Stock&)>>> changes = {
            {"offset",
             [](Stock& s) {
                 s.offsetSide = 4.0;
             }},
            {"round up",
             [](Stock& s) {
                 s.roundTo = 0.0;
             }},
            {"size",
             [](Stock& s) {
                 s.size = StockSize::Part;
             }},
            {"shape",
             [](Stock& s) {
                 s.kind = StockKind::Cylinder;
             }},
        };
        for (const auto& [label, change] : changes) {
            CAPTURE(label);
            edit(label, [&](Setup& s) { change(s.stock); });
            const auto stock = doc.stockShape(id);
            REQUIRE(stock);
            CHECK(near(setup().wcs.origin, *resolveWcsOrigin(doc, setup())));
            CHECK((setup().wcs.origin - origin).norm() > 1.0);
            if (stock->kind == StockShape::Kind::Box) {
                CHECK(stock->box.size().y() < 36.0);
                CHECK(near(stock->box.center().cwiseProduct(Vec3(1, 1, 0)),
                           axes.transpose() * kPlateMiddle));
            }
            doc.undo();
            CHECK(doc.project() == opened);
            CHECK_FALSE(doc.canUndo());
        }
        // Set back by hand, the setting is worked out as it now is.
        edit("3 to 4", [](Setup& s) { s.stock.offsetSide = 4.0; });
        edit("4 to 3", [](Setup& s) { s.stock.offsetSide = 3.0; });
        CHECK(near(doc.stockShape(id)->box.size(), Vec3(100, 35, 15)));
        const Operation& op = setup().operations.front();
        const std::string now = toolpathInputKey(doc, setup(), op);
        const Document before = Document::open(file);
        CHECK(now != toolpathInputKey(before, before.project().setups.front(),
                                      before.project().setups.front().operations.front()));
    }
    SECTION("so do the stock axes and the part's placement") {
        edit("axes", [](Setup& s) { setStockOrientation(s, WcsOrientation{}); });
        CHECK(doc.stockShape(id)->axes.isIdentity(1e-12));
        CHECK(near(setup().wcs.origin, *resolveWcsOrigin(doc, setup())));
        doc.undo();
        CHECK(doc.project() == opened);
        ::ocam::test::edit(doc).modify(
            "place", [](Project& p) { p.models.front().placement.origin.z() += 2.0; });
        CHECK(doc.stockShape(id)->box.size().y() < 36.0);
        CHECK(near(setup().wcs.origin, *resolveWcsOrigin(doc, setup())));
        doc.undo();
        CHECK(doc.project() == opened);
    }
    SECTION("a command does as the page does") {
        (void)commands::run(doc, "setup.set",
                            Json{{"setup", id.toString()}, {"stock", {{"offset_side", 4.0}}}});
        CHECK(near(doc.stockShape(id)->box.size(), Vec3(100, 35, 15)));
        CHECK(near(setup().wcs.origin, *resolveWcsOrigin(doc, setup())));
        CHECK_THROWS(
            commands::run(doc, "setup.set",
                          Json{{"setup", id.toString()}, {"worked_out_stock", Json::object()}}));
    }
    SECTION("a formula of the part's size keeps its value until then") {
        edit("formula", [](Setup& s) {
            s.operations.front().formulas["stock_to_leave"] = "#part_size_y / 100";
        });
        const auto left = [&] {
            return setup().operations.front().parameters.at("stock_to_leave").get<double>();
        };
        CHECK(left() > 0.9); // the box the project was measured on
        keepsStock();
        edit("stock", [](Setup& s) { s.stock.offsetSide = 4.0; });
        CHECK_THAT(left(), WithinAbs(angled_plate::kWidth / 100, 1e-3));
    }
    SECTION("an origin on the part's box") {
        edit("origin", [](Setup& s) { s.originFrom->from = OriginFrom::PartBox; });
        const Vec3 kept = setup().wcs.origin;
        edit("fixtures", [](Setup& s) { s.fixtureClearance = 2.5; });
        CHECK(setup().wcs.origin == kept);
        edit("offset", [](Setup& s) { s.stock.offsetSide = 4.0; });
        CHECK(near(setup().wcs.origin,
                   kPlateMiddle + axes * Vec3(-angled_plate::kLength / 2, -angled_plate::kWidth / 2,
                                              angled_plate::kThickness)));
    }
    SECTION("a setup going on from it follows it, and a copy of it has its stock") {
        const Uuid next = ::ocam::test::edit(doc).addSetup(opened.setups.front().modelId);
        CHECK(doc.stockShape(next) == doc.stockShape(id));
        edit("offset", [](Setup& s) { s.stock.offsetSide = 4.0; });
        CHECK(doc.stockShape(next) == doc.stockShape(id));
        const Setup& second = *doc.project().findSetup(next);
        CHECK(near(second.wcs.origin, *resolveWcsOrigin(doc, second)));
        doc.undo();
        doc.undo();
        CHECK(doc.project() == opened);
        (void)commands::run(doc, "setup.duplicate", Json{{"setup", id.toString()}});
        REQUIRE(doc.project().setups.size() == 2);
        CHECK(doc.project().setups[1].workedOut == opened.setups.front().workedOut);
        CHECK(doc.project().setups[1].wcs.origin == origin);
    }
}

TEST_CASE(
    "a stock setting changed and set back does not bring back what was cut from the old stock",
    "[document][stock][turned][io]") {
    const std::filesystem::path file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/project-v9/turned_stock.ocam";
    Document doc = Document::open(file);
    const Uuid id = doc.project().setups.front().id;
    const auto setBack = [&](const std::function<void(Setup&)>& change) {
        const Setup was = *doc.project().findSetup(id);
        ::ocam::test::edit(doc).modify("change", [&](Project& p) { change(*p.findSetup(id)); });
        ::ocam::test::edit(doc).modify("back",
                                       [&](Project& p) { p.findSetup(id)->stock = was.stock; });
        CHECK(doc.project().findSetup(id)->stock == was.stock);
    };

    SECTION("in the setup, and in one that takes its stock from it") {
        const Uuid next = ::ocam::test::edit(doc).addSetup(doc.project().setups.front().modelId);
        ::ocam::test::edit(doc).modify("operation", [&](Project& p) {
            Setup& s = *p.findSetup(next);
            s.operations = {p.findSetup(id)->operations.front()};
            s.operations.front().id = Uuid::generate();
            s.originFrom.reset(); // its origin does not follow the stock: only the stock differs
        });
        REQUIRE(doc.project().findSetup(next)->stock.kind == StockKind::FromSetup);
        const auto keys = [&] {
            std::vector<std::string> out;
            for (const Uuid& setup : {id, next}) {
                const Setup& s = *doc.project().findSetup(setup);
                out.push_back(toolpathInputKey(doc, s, s.operations.front()));
                out.push_back(simulationInputKey(doc, s));
            }
            return out;
        };
        const std::vector<std::string> before = keys();
        const Vec3 origin = doc.project().findSetup(next)->wcs.origin;
        setBack([](Setup& s) { s.stock.offsetSide = 4.0; });
        CHECK(doc.project().findSetup(next)->wcs.origin == origin);
        const std::vector<std::string> after = keys();
        for (std::size_t i = 0; i < before.size(); ++i) {
            CAPTURE(i);
            CHECK(after[i] != before[i]);
        }
    }
    SECTION("a stock model turned with the part is cut from its own shape, the same both times") {
        const Mat3 turned = Eigen::AngleAxisd(0.4, Vec3::UnitZ()).toRotationMatrix();
        CancelToken cancel;
        NullProgress progress;
        const Uuid cap =
            ::ocam::test::edit(doc).importModel(kFixtures / "bumpy_cap.step", cancel, progress);
        ::ocam::test::edit(doc).modify("turn", [&](Project& p) {
            for (ModelEntry& m : p.models) {
                m.placement.xAxis = turned.col(0);
                m.placement.zAxis = turned.col(2);
                if (m.id == cap) {
                    m.placement.origin.z() = angled_plate::kThickness; // over the part
                }
            }
            Setup& s = *p.findSetup(id);
            s.stock = Stock{};
            s.stock.kind = StockKind::Model;
            s.stock.model = cap;
            s.stockAxes = StockAxes{turned.col(0), turned.col(2), std::nullopt};
            s.orientation.reset();
            s.wcs.xAxis = turned.col(0);
            s.wcs.zAxis = turned.col(2);
        });
        // As version 9 wrote it: without the stock.
        const std::filesystem::path copy =
            std::filesystem::temp_directory_path() / (Uuid::generate().toString() + ".ocam");
        doc.save(copy);
        ArchiveContents archive = readArchive(readFileBytes(copy), "copy");
        Json j = parseJson(archive.projectJson, "copy");
        j["version"] = 9;
        j.at("setups").at(0).erase("worked_out_stock");
        archive.projectJson = dumpJson(j);
        writeFileAtomic(copy, writeArchive(archive));
        doc = Document::open(copy);
        std::filesystem::remove(copy);

        const auto cut = [&] {
            const Setup& s = *doc.project().findSetup(id);
            return generateToolpath(doc, s, s.operations.front(), cancel, progress);
        };
        const geom3d::Aabb3 oldBox = doc.stockShape(id)->box;
        const Vec3 origin = doc.project().findSetup(id)->wcs.origin;
        const toolpath::Toolpath before = cut();
        const std::string key = simulationInputKey(doc, *doc.project().findSetup(id));
        setBack([](Setup& s) { s.stock = sized(StockKind::Box, StockSize::Part); });
        CHECK_FALSE(doc.stockShape(id)->box == oldBox); // what is shown is measured again
        CHECK(near(doc.project().findSetup(id)->wcs.origin, origin));
        CHECK(cut() == before);
        CHECK(simulationInputKey(doc, *doc.project().findSetup(id)) == key);
    }
}

TEST_CASE("the stock a file holds is used as it is, and worked out when it has none",
          "[document][stock][turned][io]") {
    Made m = setupAlong("angled_plate.step", plateAxes());
    for (const StockKind kind :
         {StockKind::Box, StockKind::Cylinder, StockKind::Tube, StockKind::Hex}) {
        Stock s = sized(kind, StockSize::OffsetFromPart, kind == StockKind::Hex ? 0 : 2);
        s.innerDiameter = 4.0;
        setStock(m, s);
        const std::filesystem::path file =
            std::filesystem::temp_directory_path() / (Uuid::generate().toString() + ".ocam");
        m.doc.save(file);
        CHECK(Document::open(file).project() == m.doc.project());

        ArchiveContents archive = readArchive(readFileBytes(file), "file");
        const Json written = parseJson(archive.projectJson, "file");
        const auto openedWith = [&](const std::function<void(Json&)>& change) {
            Json j = written;
            change(j.at("setups").at(0));
            archive.projectJson = dumpJson(j);
            writeFileAtomic(file, writeArchive(archive));
            return Document::open(file);
        };
        // Changed by hand: the settings do not reach the stock that is there.
        const Document changed =
            openedWith([](Json& setup) { setup.at("stock")["offset_side"] = 9.0; });
        CHECK(changed.stockShape(m.setup) == m.doc.stockShape(m.setup));
        const Document without = openedWith([](Json& setup) { setup.erase("worked_out_stock"); });
        CHECK(without.project() == m.doc.project());
        if (kind == StockKind::Hex) {
            CHECK_THROWS(openedWith([](Json& setup) {
                Json& stored = setup.at("worked_out_stock");
                stored["flat_normal"] = stored.at("axis");
            }));
            CHECK_THROWS(
                openedWith([](Json& setup) { setup.at("worked_out_stock").erase("flat_normal"); }));
        }
        std::filesystem::remove(file);
    }
}

TEST_CASE("a lathe's spindle axis stays on a part turned about it",
          "[document][lathe][stock][turned]") {
    const std::filesystem::path file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/lathe-0.5/lug.ocam";
    Document doc = Document::open(file);
    const Project opened = doc.project();
    const Uuid id = opened.setups.front().id;
    const Json saved = parseJson(readArchive(readFileBytes(file), "lug").projectJson, "lug");
    const Json& at = saved.at("setups").at(0).at("wcs").at("origin");
    const Vec3 axis(at.at(0).get<double>(), at.at(1).get<double>(), at.at(2).get<double>());
    CHECK(opened.setups.front().wcs.origin == axis);

    const auto centred = [&] {
        const Setup& s = *doc.project().findSetup(id);
        CHECK(near(s.wcs.origin, axis));
        const auto stock = doc.stockShape(id);
        REQUIRE(stock);
        CHECK((stock->base - axis).head<2>().norm() < 1e-7);
    };
    ::ocam::test::edit(doc).modify(
        "operation", [&](Project& p) { p.findSetup(id)->operations.front().name = "Rough it"; });
    CHECK(doc.project().findSetup(id)->wcs.origin == axis);
    centred();
    ::ocam::test::edit(doc).modify("stock",
                                   [&](Project& p) { p.findSetup(id)->stock.diameter = 70.0; });
    centred();
    // Turned further about the spindle, it is turned about the same line of the part.
    const Vec3 onPart = doc.project().models.front().placement.toParent().inverse() * axis;
    ::ocam::test::edit(doc).modify("turn", [&](Project& p) {
        p.models.front().formulas.clear();
        p.models.front().placement =
            rotatedPlacement(p.models.front().placement, Vec3::UnitZ(), 0.5, Vec3::Zero());
    });
    const Vec3 now = doc.project().models.front().placement.toParent().inverse() *
                     doc.project().findSetup(id)->wcs.origin;
    CHECK(near(now, onPart));
}

TEST_CASE("opening leaves an origin where the file has it", "[document][wcs][turned][io]") {
    Made m = setupAlong("block_pocket.step", Mat3::Identity());
    Project p = m.doc.project();
    p.findSetup(m.setup)->wcs.origin += Vec3(0.25, 0, 0);
    const Vec3 stored = p.findSetup(m.setup)->wcs.origin;
    ::ocam::test::edit(m.doc).putProject(p);
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() / (Uuid::generate().toString() + ".ocam");
    m.doc.save(file);
    CHECK(Document::open(file).project().findSetup(m.setup)->wcs.origin == stored);
    std::filesystem::remove(file);
}

TEST_CASE("a copy of a setup and the setups after it keep their origins to the last bit",
          "[document][wcs][turned]") {
    // Measured again, an origin can come out a rounding step away (on a Mac it does), and with it
    // every key of the setup.
    Made m = setupAlong("block_pocket.step", Mat3::Identity());
    const Uuid later = ::ocam::test::edit(m.doc).addSetup(m.part);
    ::ocam::test::edit(m.doc).modify("own stock", [&](Project& p) {
        p.findSetup(later)->stock = sized(StockKind::Box, StockSize::Part);
    });
    Project p = m.doc.project();
    for (Setup& s : p.setups) {
        REQUIRE(s.originFrom);
        s.wcs.origin += Vec3(1e-12, -1e-12, 1e-12);
    }
    ::ocam::test::edit(m.doc).putProject(p);
    const Vec3 first = p.findSetup(m.setup)->wcs.origin;
    const Vec3 second = p.findSetup(later)->wcs.origin;
    CHECK(first != *resolveWcsOrigin(m.doc, *m.doc.project().findSetup(m.setup)));

    (void)commands::run(m.doc, "setup.duplicate", Json{{"setup", m.setup.toString()}});
    const std::vector<Setup>& setups = m.doc.project().setups;
    REQUIRE(setups.size() == 3);
    REQUIRE(setups[2].id == later);
    CHECK(setups[0].wcs.origin == first);
    CHECK(setups[1].wcs.origin == first);
    CHECK(setups[2].wcs.origin == second);
    const std::string copy = setups[1].id.toString();
    (void)commands::run(m.doc, "setup.remove", Json{{"setup", copy}});
    CHECK(m.doc.project().findSetup(later)->wcs.origin == second);
}

namespace {

/// The angled plate with stock around it along X picked on one of its long edges, held in the test
/// vise.
Made plateInVise() {
    Made m = setupAlong("angled_plate.step", Mat3::Identity());
    const cad::Model& model = *m.doc.model(m.part);
    std::optional<ShapeRef> edge;
    const auto type = cad::SubShapeType::Edge;
    for (int i = 1; i <= cad::subShapeCount(model, type) && !edge; ++i) {
        const auto g = cad::subShapeGeometry(model, type, i);
        if (g.kind == cad::SubShapeGeometry::Kind::Line &&
            std::abs(g.direction.dot(plateAxes().col(0))) > 1.0 - 1e-6) {
            edge = ShapeRef{m.part, type, i, cad::signatureOf(model, type, i)};
        }
    }
    REQUIRE(edge);
    WcsOrientation picks;
    picks.mode = OrientationMode::XZ;
    picks.first = AxisPick{"edge", edge, plateAxes().col(0), false};
    ::ocam::test::edit(m.doc).modify("stock", [&](Project& p) {
        Setup& s = *p.findSetup(m.setup);
        s.stock = sized(StockKind::Box, StockSize::OffsetFromPart);
        setStockOrientation(s, picks);
        setOrientation(s, WcsOrientation{});
        s.originFrom = defaultWcsOrigin(p, s);
    });
    return m;
}

void putInVise(Made& m, const Uuid& setup) {
    CancelToken cancel;
    NullProgress progress;
    const WorkholdingPackage vise = loadWorkholdingFile(kFixtures / "vise.ocamhold");
    m.doc.useWorkholding(vise, importWorkholdingBodies(vise, cancel, progress), setup);
}

} // namespace

TEST_CASE("a setup added after another starts with its stock axes",
          "[document][stock][turned][workholding][commands]") {
    namespace cmd = ocam::document::commands;
    Made m = plateInVise();
    putInVise(m, m.setup);
    const Setup first = *m.doc.project().findSetup(m.setup);
    REQUIRE(first.stockAxes->from->first->shape);
    const auto add = [&](const Json& args) {
        const Json added = cmd::run(m.doc, "setup.add", args);
        return *m.doc.project().findSetup(*Uuid::parse(added.at("id").get<std::string>()));
    };
    const auto partAxes = [](const Setup& s) {
        return s.stockAxes == StockAxes{Vec3::UnitX(), Vec3::UnitZ(), WcsOrientation{}} &&
               s.wcs.xAxis == Vec3::UnitX() && s.wcs.zAxis == Vec3::UnitZ();
    };

    SECTION("picks included, and a vise holds the stock straight") {
        const Setup second = add(Json::object());
        CHECK(second.stock.kind == StockKind::FromSetup);
        CHECK(second.stockAxes == first.stockAxes);
        // The WCS along them, on the same corner of the same stock.
        CHECK(second.orientation == WcsOrientation{});
        CHECK(near(second.wcs.xAxis, first.wcs.xAxis, 1e-12));
        CHECK(near(second.wcs.zAxis, first.wcs.zAxis, 1e-12));
        CHECK(near(second.wcs.origin, first.wcs.origin));
        const auto stock = stockMeshInWcs(m.doc, second);
        REQUIRE(stock);
        CHECK(near(stock->bounds().size(), Vec3(96, 32, 15)));

        putInVise(m, second.id);
        const auto was = fixtureBodiesInWcs(m.doc, *m.doc.project().findSetup(m.setup));
        const auto now = fixtureBodiesInWcs(m.doc, *m.doc.project().findSetup(second.id));
        REQUIRE_FALSE(was.empty());
        REQUIRE(now.size() == was.size());
        for (std::size_t i = 0; i < was.size(); ++i) {
            CAPTURE(was[i].name);
            CHECK(near(now[i].mesh.bounds().min, was[i].mesh.bounds().min));
            CHECK(near(now[i].mesh.bounds().max, was[i].mesh.bounds().max));
        }
        CHECK(*m.doc.project().findSetup(m.setup) == first);
    }
    SECTION("added by the editing function too") {
        const Uuid id = ::ocam::test::edit(m.doc).addSetup(m.part);
        CHECK(m.doc.project().findSetup(id)->stockAxes == first.stockAxes);
    }
    SECTION("of the setup named as the source, not the last one") {
        const Setup second = add(Json::object());
        ::ocam::test::edit(m.doc).modify("part axes", [&](Project& p) {
            setStockOrientation(*p.findSetup(second.id), WcsOrientation{});
        });
        CHECK(partAxes(add(Json::object())));
        const Setup fourth =
            add(Json{{"stock", {{"shape", "from_setup"}, {"source_setup", m.setup.toString()}}}});
        CHECK(fourth.stockAxes == first.stockAxes);
    }
    SECTION("part axes stay part axes") {
        ::ocam::test::edit(m.doc).modify("part axes", [&](Project& p) {
            setStockOrientation(*p.findSetup(m.setup), WcsOrientation{});
        });
        CHECK(partAxes(add(Json::object())));
    }
    SECTION("for another part, the directions without the picks") {
        CancelToken cancel;
        NullProgress progress;
        const Uuid other = ::ocam::test::edit(m.doc).importModel(kFixtures / "block_pocket.step",
                                                                 cancel, progress);
        const Setup second = add(Json{{"model", other.toString()}});
        REQUIRE(second.stockAxes);
        CHECK(second.stockAxes->x == first.stockAxes->x);
        CHECK(second.stockAxes->z == first.stockAxes->z);
        CHECK_FALSE(second.stockAxes->from);
        CHECK(m.doc.project().validate().empty());
    }
    SECTION("with stock or axes of its own, or on a lathe: as before") {
        CHECK(partAxes(add(Json{{"stock", {{"shape", "box"}, {"size", "part"}}}})));
        const Setup own = add(Json{
            {"fields",
             {{"stock_axes", {{"x", Json::array({0, 1, 0})}, {"z", Json::array({0, 0, 1})}}}}}});
        CHECK(own.stockAxes->x == Vec3::UnitY());
        CHECK_FALSE(own.stockAxes->from->first);
        const Setup onLathe = add(Json{{"machine", "generic-lathe-turret"}});
        CHECK_FALSE(onLathe.stockAxes);
        CHECK(onLathe.wcs.xAxis == Vec3::UnitX());
        CHECK(onLathe.wcs.zAxis == Vec3::UnitZ());
        // A setup after one on a lathe goes on there, without stock axes.
        const Setup after = add(Json::object());
        CHECK(after.machine == onLathe.machine);
        CHECK_FALSE(after.stockAxes);
        CHECK(after.wcs.xAxis == Vec3::UnitX());
        CHECK(after.wcs.zAxis == Vec3::UnitZ());
        CHECK(after.originFrom->from == OriginFrom::PartBox);
        // Back on the mill, from the first setup: its axes and picks, the mill's origin.
        const Setup onMill =
            add(Json{{"machine", first.machine},
                     {"stock", {{"shape", "from_setup"}, {"source_setup", m.setup.toString()}}}});
        CHECK(onMill.stockAxes == first.stockAxes);
        CHECK(near(onMill.wcs.origin, first.wcs.origin));
        CHECK_THROWS(cmd::run(m.doc, "setup.add", Json{{"machine", "no-such-machine"}}));
    }
    SECTION("switching a setup to stock from an earlier one leaves its axes") {
        const Setup second = add(Json{{"stock", {{"shape", "box"}, {"size", "part"}}}});
        (void)cmd::run(
            m.doc, "setup.set",
            Json{{"setup", second.id.toString()},
                 {"stock", {{"shape", "from_setup"}, {"source_setup", m.setup.toString()}}}});
        CHECK(partAxes(*m.doc.project().findSetup(second.id)));
    }
}
