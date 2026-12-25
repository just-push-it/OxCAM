// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A model's bounds along turned axes (#554): the part itself, curved faces included, never short.

#include "FixtureSpecs.hpp"

#include <ocam/cad/Model.hpp>
#include <ocam/cad/Tessellation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <future>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace ocam;

namespace {

cad::Model fixture(const std::string& name) {
    return cad::Model::importStep(std::filesystem::path(OCAM_FIXTURE_DIR) / name);
}

Mat3 turnedAbout(const Vec3& axis, double angle) {
    return Eigen::AngleAxisd(angle, axis.normalized()).toRotationMatrix();
}

/// Axes turned any way, the same ones every run and with every compiler.
std::vector<Mat3> anyAxes(int count) {
    std::mt19937 random(554);
    const auto next = [&] {
        return static_cast<double>(random()) / 4294967296.0;
    };
    std::vector<Mat3> out;
    while (static_cast<int>(out.size()) < count) {
        // One at a time: compilers differ in the order they evaluate arguments in.
        const double x = 2 * next() - 1;
        const double y = 2 * next() - 1;
        const double z = 2 * next() - 1;
        const Vec3 axis(x, y, z);
        if (axis.norm() > 0.1 && axis.norm() < 1.0) {
            out.push_back(turnedAbout(axis, 2 * kPi * next()));
        }
    }
    return out;
}

} // namespace

TEST_CASE("bounds along turned axes are the part's size there", "[cad][bounds]") {
    using namespace fixtures::angled_plate;
    const cad::Model plate = fixture("angled_plate.step");
    const geom3d::Aabb3 along = plate.bounds(turnedAbout(Vec3::UnitZ(), kAngle));
    CHECK((along.size() - Vec3(kLength, kWidth, kThickness)).norm() < 1e-6);
    // Any other angle: the straight middle's reach and an end's radius.
    for (const double angle : {0.1, 0.7, 1.3, 2.9}) {
        const geom3d::Aabb3 b = plate.bounds(turnedAbout(Vec3::UnitZ(), kAngle + angle));
        const double straight = kLength - kWidth;
        CHECK(std::abs(b.size().x() - (straight * std::abs(std::cos(angle)) + kWidth)) < 1e-6);
        CHECK(std::abs(b.size().y() - (straight * std::abs(std::sin(angle)) + kWidth)) < 1e-6);
    }
}

TEST_CASE("no part sticks out of its bounds along any axes", "[cad][bounds]") {
    for (const char* name :
         {"angled_plate.step", "bumpy_cap.step", "dome.step", "fillet_pocket.step", "flange.step",
          "swarf.step", "tapered.step", "grooved.step", "rotary_shaft.step", "wedge_hole.step",
          "barrel_cam.step", "corner_holes.step"}) {
        const cad::Model model = fixture(name);
        const std::vector<Vec3> points = cad::tessellate(model, {0.002, 0.1}).vertices;
        double out = 0.0;
        double loose = 0.0;
        for (const Mat3& axes : anyAxes(40)) {
            const geom3d::Aabb3 b = model.bounds(axes);
            geom3d::Aabb3 reached;
            for (const Vec3& p : points) {
                reached.extend(axes.transpose() * p);
            }
            out =
                std::max({out, (b.min - reached.min).maxCoeff(), (reached.max - b.max).maxCoeff()});
            loose = std::max(
                {loose, (reached.min - b.min).maxCoeff(), (b.max - reached.max).maxCoeff()});
        }
        CAPTURE(name, out, loose);
        CHECK(out < 1e-6);
        CHECK(loose < 0.002); // the fine mesh's own deflection: no larger than the part
    }
}

TEST_CASE("a round part stays centred however it is turned about its axis", "[cad][bounds]") {
    // On a lathe the middle of the part's box is the spindle axis.
    for (const char* name : {"shaft.step", "tapered.step", "grooved.step", "spool.step"}) {
        const cad::Model model = fixture(name);
        const geom3d::Aabb3 own = model.info().bounds;
        for (const double angle : {0.02, 0.4, 0.7, 1.1, 2.5}) {
            const geom3d::Aabb3 b = model.bounds(turnedAbout(Vec3::UnitZ(), angle));
            CAPTURE(name, angle);
            CHECK((b.center() - own.center()).norm() < 1e-7);
            CHECK((b.size() - own.size()).norm() < 1e-6);
        }
    }
}

TEST_CASE("bounds along turned axes from several threads", "[cad][bounds]") {
    const cad::Model model = fixture("bumpy_cap.step");
    const std::vector<Mat3> axes = anyAxes(12);
    std::vector<std::vector<geom3d::Aabb3>> found(4);
    {
        // Futures of std::async: each waits for its thread, also when something here throws.
        std::vector<std::future<void>> threads;
        for (auto& mine : found) {
            threads.push_back(std::async(std::launch::async, [&] {
                for (const Mat3& a : axes) {
                    mine.push_back(model.bounds(a));
                }
            }));
        }
        for (std::future<void>& t : threads) {
            t.get();
        }
    }
    const cad::Model alone = fixture("bumpy_cap.step");
    for (std::size_t i = 0; i < axes.size(); ++i) {
        for (const auto& mine : found) {
            CHECK(mine[i] == alone.bounds(axes[i]));
        }
    }
}

// Run by name: the time turned bounds take on a large model, beside what its own box takes.
// Prints, checks nothing.
TEST_CASE("turned bounds timings", "[.][boundsbench]") {
    using Clock = std::chrono::steady_clock;
    const auto timed = [](const char* what, auto&& run) {
        const auto start = Clock::now();
        run();
        std::cout << what << ": "
                  << std::chrono::duration<double, std::milli>(Clock::now() - start).count()
                  << " ms\n";
    };
    std::vector<cad::Model> parts;
    for (const char* name : {"corner_holes.step", "flange.step", "fillet_pocket.step",
                             "hole_ends.step", "bumpy_cap.step"}) {
        const cad::Model part = fixture(name);
        for (int i = 0; i < 40; ++i) {
            Transform3 at = Transform3::Identity();
            at.translation() = Vec3(150.0 * (i % 8), 150.0 * (i / 8), 40.0 * parts.size());
            parts.push_back(cad::transformed(part, at));
        }
    }
    const cad::Model model = cad::compound(parts);
    timed("its own box, volume and area", [&] { (void)model.info(); });
    std::cout << model.info().faces << " faces\n";
    timed("its mesh", [&] { (void)cad::tessellate(model); });
    const std::vector<Mat3> axes = anyAxes(2);
    timed("first turned axes", [&] { (void)model.bounds(axes[0]); });
    timed("next turned axes", [&] { (void)model.bounds(axes[1]); });
    timed("the same axes, 1000 times", [&] {
        for (int i = 0; i < 1000; ++i) {
            (void)model.bounds(axes[1]);
        }
    });
}
