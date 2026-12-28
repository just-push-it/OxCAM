// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Turning finishes In control on whole projects.

#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <vector>

using namespace ocam;
using namespace ocam::document;

TEST_CASE("a finish In control past a cross hole adds no moves that run backwards (#606)",
          "[document][lathe][turning][noseComp]") {
    // The bore is drilled 2 mm under size, so the finish goes past the cross hole. The part's
    // profile has steps of 2 um where the hole meets the bore.
    const Document doc = Document::open(std::filesystem::path(OCAM_SOURCE_DIR) /
                                        "tests/fixtures/lathe-0.5/cross_hole_bore.ocam");
    const Setup& setup = doc.project().setups.front();
    const auto op = std::ranges::find(setup.operations, "Finish bore", &Operation::name);
    REQUIRE(op != setup.operations.end());
    CancelToken cancel;
    NullProgress progress;
    const auto path = generateToolpath(doc, setup, *op, cancel, progress);

    std::vector<Vec2> program; // Z, X
    Vec3 from = path.start;
    for (const toolpath::Move& m : path.moves) {
        if (m.feedClass == toolpath::FeedClass::Cut) {
            for (const Vec3& at : {from, m.end}) {
                const Vec2 q(at.z(), at.x());
                if (program.empty() || (q - program.back()).norm() > 1e-6) {
                    program.push_back(q);
                }
            }
        }
        from = m.end;
    }
    REQUIRE(program.size() > 3);
    CHECK(program.back().x() < -42.0);

    // Where a control takes the nose's centre, on the axis' side of the program.
    const double nose = 0.4;
    const auto along = [&](std::size_t k) {
        return Vec2((program[k + 1] - program[k]).normalized());
    };
    const auto square = [&](std::size_t k) {
        return Vec2(-along(k).y(), along(k).x());
    };
    std::vector<Vec2> centre{program.front() + nose * square(0)};
    for (std::size_t k = 1; k + 1 < program.size(); ++k) {
        const Vec2 u = square(k - 1);
        const Vec2 v = square(k);
        centre.push_back(program[k] + nose * (u + v) / (1.0 + u.dot(v)));
    }
    centre.push_back(program.back() + nose * square(program.size() - 2));
    int backwards = 0;
    for (std::size_t k = 0; k + 1 < program.size(); ++k) {
        backwards += (centre[k + 1] - centre[k]).dot(along(k)) < -1e-9 ? 1 : 0;
    }
    CHECK(backwards <= 4); // from the steps themselves
}
