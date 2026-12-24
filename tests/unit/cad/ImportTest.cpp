// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FixtureSpecs.hpp"

#include <ocam/cad/Assembly.hpp>
#include <ocam/cad/Model.hpp>
#include <ocam/cad/Tessellation.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace ocam;
using namespace ocam::fixtures;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

std::filesystem::path fixture(const char* name) {
    return std::filesystem::path(OCAM_FIXTURE_DIR) / name;
}

} // namespace

TEST_CASE("STEP import: block with pocket", "[cad][import]") {
    using namespace block_pocket;
    const cad::Model model = cad::Model::importStep(fixture("block_pocket.step"));
    const cad::ModelInfo info = model.info();
    CHECK(info.solids == 1);
    CHECK_THAT(info.volume, WithinRel(kVolume, 1e-6));
    CHECK_THAT(info.bounds.size().x(), WithinRel(kLength, 1e-6));
    CHECK_THAT(info.bounds.size().y(), WithinRel(kWidth, 1e-6));
    CHECK_THAT(info.bounds.size().z(), WithinRel(kHeight, 1e-6));
    CHECK_THAT(info.bounds.min.z(), WithinAbs(0.0, 1e-6));
}

TEST_CASE("STEP import converts inch files to millimetres", "[cad][import]") {
    using namespace block_pocket;
    const cad::ModelInfo mm = cad::Model::importStep(fixture("block_pocket.step")).info();
    const cad::ModelInfo in = cad::Model::importStep(fixture("block_pocket_inch.step")).info();
    CHECK_THAT(in.volume, WithinRel(mm.volume, 1e-6));
    CHECK_THAT(in.bounds.max.x(), WithinRel(kLength, 1e-6));
    CHECK_THAT(in.bounds.max.z(), WithinRel(kHeight, 1e-6));
}

TEST_CASE("STEP import: stepped shaft", "[cad][import]") {
    const cad::ModelInfo info = cad::Model::importStep(fixture("shaft.step")).info();
    CHECK(info.solids == 1);
    CHECK_THAT(info.volume, WithinRel(shaft::kVolume, 1e-6));
    CHECK_THAT(info.bounds.size().z(), WithinRel(shaft::kMajorLength + shaft::kMinorLength, 1e-6));
}

TEST_CASE("STEP import errors", "[cad][import]") {
    try {
        (void)cad::Model::importStep(fixture("does_not_exist.step"));
        FAIL("expected an exception");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Io);
    }

    const auto garbage = std::filesystem::temp_directory_path() / "oxcam_garbage.step";
    std::ofstream(garbage) << "this is not ISO-10303-21\n";
    try {
        (void)cad::Model::importStep(garbage);
        FAIL("expected an exception");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Parse);
    }
    std::filesystem::remove(garbage);
}

TEST_CASE("STEP data with an edge that does not end on a vertex is refused, not a crash (#506)",
          "[cad][import]") {
    for (const char* name : {"block_pocket.step", "shaft.step"}) {
        INFO(name);
        // An edge's first vertex made a plain VERTEX, as in a damaged or hand-edited file.
        std::string text = cad::Model::importStep(fixture(name)).exportStepData();
        const std::size_t at = text.find("VERTEX_POINT('',");
        REQUIRE(at != std::string::npos);
        const std::size_t end = text.find(';', at);
        text.replace(at, end - at, "VERTEX('')");
        CancelToken cancel;
        NullProgress progress;
        try {
            (void)cad::Model::importStepData(text, name, cancel, progress);
            FAIL("expected an exception");
        } catch (const Error& e) {
            CHECK(e.code() == ErrorCode::Parse);
            CHECK(std::string(e.what()).find("should end on a VERTEX_POINT; #") !=
                  std::string::npos);
        }
        const auto path = std::filesystem::temp_directory_path() / "oxcam_plain_vertex.step";
        std::ofstream(path, std::ios::binary) << text;
        CHECK_THROWS_AS(cad::Model::importStep(path), Error);
        std::filesystem::remove(path);
    }
}

TEST_CASE("damaged STEP files that crashed OpenCASCADE are refused (#506)", "[cad][import]") {
    // tests/fuzz/regressions/step: files that crashed 0.5.0 (fuzz_step's, a vertex whose point is
    // a POINT_ON_CURVE, a curve that is its own 3D curve), each refused now, as a model and as a
    // machine's parts.
    int files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(OCAM_STEP_REGRESSIONS)) {
        INFO(entry.path().filename().string());
        ++files;
        CHECK_THROWS_AS(cad::Model::importStep(entry.path()), Error);
        // The same file as a machine part, through the assembly import.
        CancelToken cancel;
        NullProgress progress;
        CHECK_THROWS_AS(cad::importStepAssembly(entry.path(), cancel, progress), Error);
    }
    CHECK(files == 8);
}

TEST_CASE("valid STEP files the damage checks must not refuse (#506)", "[cad][import]") {
    // The block, with entities added that no solid uses, as CAD programs write them: a styled item
    // whose style's context is the presentation representation holding it (a loop the schema
    // allows), a vertex on a 2D point in a plain representation, and units.
    const std::string extras[] = {
        "#9001=REPRESENTATION_CONTEXT('3D','3D');\n"
        "#9002=CARTESIAN_POINT('',(0.,0.,0.));\n"
        "#9003=COLOUR_RGB('',1.,0.,0.);\n"
        "#9004=FILL_AREA_STYLE_COLOUR('',#9003);\n"
        "#9005=FILL_AREA_STYLE('',(#9004));\n"
        "#9006=SURFACE_STYLE_FILL_AREA(#9005);\n"
        "#9007=SURFACE_SIDE_STYLE('',(#9006));\n"
        "#9008=SURFACE_STYLE_USAGE(.BOTH.,#9007);\n"
        "#9009=PRESENTATION_STYLE_BY_CONTEXT((#9008),#9011);\n"
        "#9010=STYLED_ITEM('',(#9009),#9002);\n"
        "#9011=MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',(#9010),#9001);\n",
        "#9001=REPRESENTATION_CONTEXT('2D','2D');\n"
        "#9002=CARTESIAN_POINT('',(1.,2.));\n"
        "#9003=VERTEX_POINT('',#9002);\n"
        "#9004=REPRESENTATION('',(#9003),#9001);\n",
        // A degree as Creo writes it, without dimensional exponents (#555).
        "#9001=(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.));\n"
        "#9002=PLANE_ANGLE_MEASURE_WITH_UNIT(PLANE_ANGLE_MEASURE(1.745329251994E-2),#9001);\n"
        "#9003=(CONVERSION_BASED_UNIT('DEGREE',#9002)NAMED_UNIT(*)PLANE_ANGLE_UNIT());\n",
        // A solid angle unit with its parts in another order (#555).
        "#9001=DIMENSIONAL_EXPONENTS(0.,0.,0.,0.,0.,0.,0.);\n"
        "#9002=(NAMED_UNIT(#9001)SOLID_ANGLE_UNIT()SI_UNIT($,.STERADIAN.));\n",
    };
    const cad::Model block = cad::Model::importStep(fixture("block_pocket.step"));
    const double volume = block.info().volume;
    for (const std::string& extra : extras) {
        INFO(extra);
        std::string text = block.exportStepData();
        const std::size_t data = text.find("DATA;");
        REQUIRE(data != std::string::npos);
        const std::size_t end = text.find("ENDSEC;", data);
        REQUIRE(end != std::string::npos);
        text.insert(end, extra);
        CancelToken cancel;
        NullProgress progress;
        CHECK_THAT(cad::Model::importStepData(text, "extra.step", cancel, progress).info().volume,
                   WithinRel(volume, 1e-9));
        const auto path = std::filesystem::temp_directory_path() / "oxcam_valid_extra.step";
        std::ofstream(path, std::ios::binary) << text;
        CHECK_THAT(cad::Model::importStep(path).info().volume, WithinRel(volume, 1e-9));
        const auto parts = cad::importStepAssembly(path, cancel, progress);
        CHECK(parts.size() == 1);
        std::filesystem::remove(path);
    }
}

TEST_CASE("STEP import honours cancellation", "[cad][import]") {
    CancelToken cancel;
    cancel.requestCancel();
    NullProgress progress;
    CHECK_THROWS_AS(cad::Model::importStep(fixture("block_pocket.step"), cancel, progress),
                    OperationCancelled);
}

TEST_CASE("STEP export round-trips", "[cad][import]") {
    const cad::Model model = cad::Model::importStep(fixture("hole_plate.step"));
    const auto path = std::filesystem::temp_directory_path() / "oxcam_roundtrip.step";
    model.exportStep(path);
    CHECK_THAT(cad::Model::importStep(path).info().volume, WithinRel(model.info().volume, 1e-9));
    std::filesystem::remove(path);
}

TEST_CASE("tessellation is closed and matches the B-rep volume", "[cad][mesh]") {
    for (const char* name :
         {"block_pocket.step", "hole_plate.step", "boss_plate.step", "shaft.step"}) {
        INFO(name);
        const cad::Model model = cad::Model::importStep(fixture(name));
        const geom3d::Mesh mesh = cad::tessellate(model, {0.005, 0.2});
        CHECK(mesh.isClosed());
        CHECK_THAT(mesh.signedVolume(), WithinRel(model.info().volume, 2e-3));
        // Facets are inscribed, so curved extents may shrink by up to the deflection per side.
        CHECK((mesh.bounds().size() - model.info().bounds.size()).cwiseAbs().maxCoeff() <=
              2 * 0.005);
    }
}
