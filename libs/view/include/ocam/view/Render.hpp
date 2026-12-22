// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A PNG of a project without a window (ADR-0010 section 5): the scene the GUI's 3D view shows,
// drawn in an offscreen OpenCASCADE view. `oxcam-cli render`, the MCP `render` tool and the
// Python bindings call it with the same JSON arguments.

#pragma once

#include "ocam/view/Colors.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ocam::view {

struct RenderOptions {
    std::optional<Uuid> setup; ///< None: the project's first setup (or the models alone).
    /// Where the camera looks from, as the setup's machine stands (DL-0077): iso, top, bottom,
    /// front, back, left or right.
    std::string view = "iso";
    int width = 1200;
    int height = 800;
    /// For paper (the arguments' style "print"): a white background, dark edges and a WCS triad
    /// sized to the picture. renderOptionsFromJson sets `colors` with it.
    bool print = false;
    bool part = true;     ///< The part models.
    bool stock = true;    ///< The setup's stock.
    bool fixtures = true; ///< Fixtures and workholding.
    enum class Toolpaths { None, All, Operation };
    /// The toolpaths of the setup's enabled operations, of one enabled operation (drawn
    /// emphasized), or none. renderOptionsFromJson makes none the default with a simulation, as
    /// the GUI's simulation shows it.
    Toolpaths toolpaths = Toolpaths::All;
    std::optional<Uuid> operation; ///< With Toolpaths::Operation.
    /// The simulated stock at a playback position instead of the stock: after `move` moves of
    /// `operation` (all of them when unset; past the last, the last with a warning), with the
    /// tool where it is then. `stock` does not hide it.
    struct Simulation {
        Uuid operation;
        std::optional<std::size_t> move;
        bool tool = true;
    };
    std::optional<Simulation> simulation;
    Colors colors;
    /// Stops the toolpaths and the simulation it computes (OperationCancelled); none: runs on.
    CancelToken* cancel = nullptr;
};

/// Arguments of render (see renderArgsSchema), validated against the project: setup and
/// operations by id or name. Throws Error(InvalidArgument) naming the argument.
RenderOptions renderOptionsFromJson(const document::Document& doc, const Json& args);
/// JSON Schema of render's arguments.
Json renderArgsSchema();

struct RenderResult {
    std::vector<std::uint8_t> png;
    int width = 0;
    int height = 0;
    std::optional<Uuid> setup;
    /// What could not be drawn (an operation whose toolpath does not generate).
    std::vector<std::string> warnings;
};

/// Why render cannot draw on this computer.
class RenderUnavailable : public Error {
public:
    enum class Reason {
        NoDisplay, ///< No display to open (Linux without X: run under xvfb-run).
        NoOpenGL,  ///< The OpenGL driver cannot draw offscreen.
        Platform,  ///< Not available on this platform yet.
    };
    RenderUnavailable(Reason reason, const std::string& message)
        : Error(ErrorCode::Unsupported, message), reason_(reason) {}
    Reason reason() const noexcept { return reason_; }
    /// "NoDisplay", "NoOpenGL" or "Unsupported": the error code the CLI and MCP report.
    std::string_view name() const noexcept;

private:
    Reason reason_;
};

/// Draws the project's scene as `options` say. Throws RenderUnavailable when there is no display
/// or OpenGL, Error for the project (a simulation that fails).
RenderResult render(const document::Document& doc, const RenderOptions& options);

/// Sends OpenCASCADE's messages to stderr (stdout is the CLI's JSON or the MCP stream). render
/// does it the first time; a program that renders on another thread calls it first, on its
/// main thread, since it changes OpenCASCADE's process-wide printers.
void sendMessagesToStderr();

} // namespace ocam::view
