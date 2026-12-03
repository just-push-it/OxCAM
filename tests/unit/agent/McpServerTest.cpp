// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The MCP server's order of answers and cancellation (ADR-0010 section 5), driven directly: the
// test runs what is posted to the documents' thread itself, so what happens before what does not
// depend on timing.

#include <ocam/agent/McpServer.hpp>
#include <ocam/foundation/Json.hpp>

#include <catch2/catch_test_macros.hpp>

#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

using ocam::Json;
using ocam::agent::McpServer;

namespace {

/// The messages sent, and the tasks posted to the documents' thread (run only when told).
struct Harness {
    std::mutex mutex;
    std::vector<Json> sent;
    std::deque<std::function<void()>> posted;
    McpServer server{[this](const Json& m) {
                         std::lock_guard lock(mutex);
                         sent.push_back(m);
                     },
                     [this](std::function<void()> task) {
                         std::lock_guard lock(mutex);
                         posted.push_back(std::move(task));
                     }};

    ~Harness() {
        server.cancelAll();
        runPosted();
        server.waitIdle();
    }

    /// Runs what was posted, in order, as the documents' thread would.
    void runPosted() {
        for (;;) {
            std::function<void()> task;
            {
                std::lock_guard lock(mutex);
                if (posted.empty()) {
                    return;
                }
                task = std::move(posted.front());
                posted.pop_front();
            }
            task();
        }
    }

    /// Where among the messages sent the answer to `id` is; -1 when there is none.
    int answerAt(int id) {
        std::lock_guard lock(mutex);
        for (std::size_t i = 0; i < sent.size(); ++i) {
            if (sent[i].contains("id") && sent[i].at("id") == id) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void call(int id, const std::string& tool, const Json& arguments) {
        server.receive(Json{{"jsonrpc", "2.0"},
                            {"id", id},
                            {"method", "tools/call"},
                            {"params", {{"name", tool}, {"arguments", arguments}}}}
                           .dump());
    }
};

void start(Harness& h) {
    h.server.receive(Json{{"jsonrpc", "2.0"},
                          {"id", 1},
                          {"method", "initialize"},
                          {"params",
                           {{"protocolVersion", "2025-06-18"},
                            {"capabilities", Json::object()},
                            {"clientInfo", {{"name", "test"}, {"version", "1"}}}}}}
                         .dump());
    h.runPosted();
    h.call(2, "open", Json{{"path", OCAM_FIXTURE_DIR "/sample_project.ocam"}});
    h.runPosted();
    h.server.waitIdle();
    REQUIRE(h.answerAt(2) >= 0);
}

} // namespace

TEST_CASE("a ping is answered while a tool waits its turn, and the tool after it", "[agent][mcp]") {
    Harness h;
    start(h);
    h.call(3, "simulate", Json{{"resolution", 1.0}});
    // Not run yet: the documents' thread has not taken it.
    h.server.receive(R"({"jsonrpc":"2.0","id":4,"method":"ping"})");
    CHECK(h.answerAt(4) >= 0);
    CHECK(h.answerAt(3) == -1);
    CHECK(h.server.pending() == 1);
    h.runPosted();
    h.server.waitIdle();
    REQUIRE(h.answerAt(3) >= 0);
    CHECK(h.answerAt(4) < h.answerAt(3));
}

TEST_CASE("a tool cancelled before it runs gets no answer", "[agent][mcp]") {
    Harness h;
    start(h);
    h.call(5, "simulate", Json{{"resolution", 1.0}});
    h.server.receive(
        R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":5}})");
    h.runPosted();
    h.server.waitIdle();
    CHECK(h.answerAt(5) == -1);
    CHECK(h.server.pending() == 0);
    // The session goes on.
    h.server.receive(R"({"jsonrpc":"2.0","id":6,"method":"ping"})");
    CHECK(h.answerAt(6) >= 0);
}
