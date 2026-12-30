// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The window procedure and styles of the offscreen window, before OpenCASCADE's headers.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "ocam/view/ProjectScene.hpp"
#include "ocam/view/Render.hpp"
#include "ocam/view/Scene.hpp"
#include "ocam/view/SimulationFrame.hpp"

#include <ocam/document/Generate.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/geom2d/Bounds.hpp>

#include <fmt/format.h>
#include <miniz.h>

#include <Aspect_DisplayConnection.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_Camera.hxx>
#include <Image_PixMap.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_PrinterOStream.hxx>
#include <OpenGl_Context.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Standard_Failure.hxx>
#include <V3d_View.hxx>
#include <algorithm>
#include <array>
#include <cstring>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>
#include <mutex>

#if defined(_WIN32)
#include <WNT_WClass.hxx>
#include <WNT_Window.hxx>
#elif !defined(__APPLE__)
#include <Xw_Window.hxx>
#endif

namespace ocam::view {

namespace {

constexpr int kMinSize = 16;
constexpr int kMaxSize = 4096;

struct NamedView {
    const char* name;
    /// From the target towards the eye, in the world as the machine stands.
    double x, y, z;
    Vec3 eye() const { return Vec3(x, y, z); }
};
constexpr std::array<NamedView, 7> kViews{{
    {"iso", 1.0, -1.0, 1.0},
    {"top", 0.0, 0.0, 1.0},
    {"bottom", 0.0, 0.0, -1.0},
    {"front", 0.0, -1.0, 0.0},
    {"back", 0.0, 1.0, 0.0},
    {"left", -1.0, 0.0, 0.0},
    {"right", 1.0, 0.0, 0.0},
}};

Error invalid(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

std::string text(const Json& value) {
    return value.is_string() ? value.get<std::string>() : value.dump();
}

/// A setup by id or name.
const document::Setup& setupArg(const document::Project& p, const Json& value) {
    if (!value.is_string()) {
        throw invalid("setup must be a setup's id or name");
    }
    const std::string ref = value.get<std::string>();
    if (const auto id = Uuid::parse(ref)) {
        if (const document::Setup* s = p.findSetup(*id)) {
            return *s;
        }
    }
    const document::Setup* found = nullptr;
    for (const auto& s : p.setups) {
        if (s.name == ref) {
            if (found) {
                throw invalid(
                    fmt::format("setup: more than one setup is named '{}': use its id", ref));
            }
            found = &s;
        }
    }
    if (!found) {
        throw invalid(fmt::format("setup: no setup '{}'", ref));
    }
    return *found;
}

/// An operation of `setup` by id or name.
const document::Operation& operationArg(const document::Setup& setup, const Json& value,
                                        std::string_view arg) {
    if (!value.is_string()) {
        throw invalid(fmt::format("{} must be an operation's id or name", arg));
    }
    const std::string ref = value.get<std::string>();
    const auto id = Uuid::parse(ref);
    // By id first, as setupArg: a name that happens to be another operation's id does not hide it.
    if (id) {
        for (const auto& op : setup.operations) {
            if (op.id == *id) {
                return op;
            }
        }
    }
    const document::Operation* found = nullptr;
    for (const auto& op : setup.operations) {
        if (op.name == ref) {
            if (found) {
                throw invalid(
                    fmt::format("{}: more than one operation of {} is named '{}': use its id", arg,
                                setup.name, ref));
            }
            found = &op;
        }
    }
    if (!found) {
        throw invalid(fmt::format("{}: setup {} has no operation '{}'", arg, setup.name, ref));
    }
    return *found;
}

bool boolArg(const Json& args, const char* name, bool fallback) {
    const auto it = args.find(name);
    if (it == args.end()) {
        return fallback;
    }
    if (!it->is_boolean()) {
        throw invalid(fmt::format("{} must be true or false", name));
    }
    return it->get<bool>();
}

int sizeArg(const Json& args, const char* name, int fallback) {
    const auto it = args.find(name);
    if (it == args.end()) {
        return fallback;
    }
    if (!it->is_number_integer() || it->get<long long>() < kMinSize ||
        it->get<long long>() > kMaxSize) {
        throw invalid(fmt::format("{} must be a whole number of pixels from {} to {}", name,
                                  kMinSize, kMaxSize));
    }
    return it->get<int>();
}

/// The PNG of an RGB image, rows top-down.
std::vector<std::uint8_t> encodePng(const std::vector<std::uint8_t>& rgb, int width, int height) {
    std::size_t size = 0;
    void* png = tdefl_write_image_to_png_file_in_memory(rgb.data(), width, height, 3, &size);
    if (!png) {
        throw Error(ErrorCode::Internal, "could not encode the picture as PNG");
    }
    std::vector<std::uint8_t> bytes(static_cast<const std::uint8_t*>(png),
                                    static_cast<const std::uint8_t*>(png) + size);
    mz_free(png);
    return bytes;
}

/// A window OpenGL draws into without showing it.
occ::handle<Aspect_Window> offscreenWindow(const occ::handle<Aspect_DisplayConnection>& display,
                                           int width, int height) {
#if defined(_WIN32)
    (void)display;
    static const occ::handle<WNT_WClass> windowClass =
        new WNT_WClass("OxCAM_render", reinterpret_cast<void*>(DefWindowProcW),
                       CS_VREDRAW | CS_HREDRAW, 0, 0, ::LoadCursor(nullptr, IDC_ARROW));
    occ::handle<WNT_Window> window = new WNT_Window("OxCAM render", windowClass, WS_POPUP, 0, 0,
                                                    width, height, Quantity_NOC_BLACK);
    window->SetVirtual(true);
    return window;
#elif defined(__APPLE__)
    (void)display;
    (void)width;
    (void)height;
    throw RenderUnavailable(RenderUnavailable::Reason::Platform,
                            "render is not available on macOS yet");
#else
    occ::handle<Xw_Window> window = new Xw_Window(display, "OxCAM render", 0, 0, width, height);
    window->SetVirtual(true);
    return window;
#endif
}

/// OpenCASCADE's messages (an old OpenGL driver's warnings, for one) on stderr: stdout is the
/// caller's, the CLI's JSON or the MCP stream.
void messagesToStderrOnce() {
    static std::once_flag once;
    std::call_once(once, [] {
        const occ::handle<Message_Messenger>& messenger = Message::DefaultMessenger();
        Message_Gravity level = Message_Info;
        for (const auto& printer : messenger->Printers()) {
            if (printer->IsKind(STANDARD_TYPE(Message_PrinterOStream))) {
                level = printer->GetTraceLevel();
            }
        }
        messenger->RemovePrinters(STANDARD_TYPE(Message_PrinterOStream));
        messenger->AddPrinter(new Message_PrinterOStream("cerr", false, level));
    });
}

/// The WCS triad of a picture for paper: the length of its axes and the height of their names,
/// over the shorter side of the picture.
constexpr double kPrintAxis = 0.16;
constexpr double kPrintLabel = 0.078;

/// Fits the view to what is shown and to the triad with its labels. V3d_View::FitAll leaves the
/// triad out: AIS_Trihedron is an infinite object to it.
void fitWithTriad(const V3d_View& view, const std::optional<document::Frame>& wcs) {
    const occ::handle<Graphic3d_Camera>& camera = view.Camera();
    const Bnd_Box bounds = view.View()->MinMaxValues();
    if (bounds.IsVoid()) {
        return;
    }
    const gp_Dir up = camera->OrthogonalizedUp();
    const gp_Dir right = camera->Direction().Crossed(up);
    // On the picture's plane, from the camera's centre.
    const auto onPicture = [&](const gp_Pnt& p) {
        const gp_Vec d(camera->Center(), p);
        return Vec2(d.Dot(gp_Vec(right)), d.Dot(gp_Vec(up)));
    };
    geom2d::Aabb2 shown;
    const gp_Pnt low = bounds.CornerMin();
    const gp_Pnt high = bounds.CornerMax();
    for (int corner = 0; corner < 8; ++corner) {
        shown.extend(onPicture(gp_Pnt((corner & 1) != 0 ? high.X() : low.X(),
                                      (corner & 2) != 0 ? high.Y() : low.Y(),
                                      (corner & 4) != 0 ? high.Z() : low.Z())));
    }
    std::optional<document::Frame> frame;
    try {
        if (wcs) {
            frame = wcs->normalized();
        }
    } catch (const Error&) {
        // invalid: no triad is drawn
    }
    // The picture's size over its shorter side, which is the camera's scale.
    const double aspect = camera->Aspect();
    const Vec2 size(std::max(aspect, 1.0), std::max(1.0 / aspect, 1.0));
    constexpr double kFilled = 0.94; // the rest is margin
    // The triad's size follows the scale and the scale the triad's: a few rounds settle it.
    geom2d::Aabb2 all = shown;
    double scale = camera->Scale();
    for (int round = 0; round < 30; ++round) {
        all = shown;
        if (frame) {
            const auto point = [&](const Vec3& p) {
                return onPicture(gp_Pnt(p.x(), p.y(), p.z()));
            };
            all.extend(point(frame->origin));
            for (const Vec3& axis : {frame->xAxis, frame->yAxis(), frame->zAxis}) {
                // A label stands to the right of its axis' end and above it.
                const Vec2 tip = point(frame->origin + kPrintAxis * scale * axis);
                all.extend(tip);
                all.extend(tip + Vec2::Constant(kPrintLabel * scale));
            }
        }
        const Vec2 extent = all.size();
        scale = std::max({extent.x() / size.x(), extent.y() / size.y(), 1e-6}) / kFilled;
    }
    const Vec2 middle = all.center();
    const gp_Vec move = middle.x() * gp_Vec(right) + middle.y() * gp_Vec(up);
    camera->SetEyeAndCenter(camera->Eye().Translated(move), camera->Center().Translated(move));
    camera->SetScale(scale);
}

} // namespace

void sendMessagesToStderr() {
    messagesToStderrOnce();
}

std::string_view RenderUnavailable::name() const noexcept {
    switch (reason_) {
    case Reason::NoDisplay:
        return "NoDisplay";
    case Reason::NoOpenGL:
        return "NoOpenGL";
    case Reason::Platform:
        return "Unsupported";
    }
    return "Unsupported";
}

Json renderArgsSchema() {
    Json views = Json::array();
    for (const NamedView& v : kViews) {
        views.push_back(v.name);
    }
    const Json ref{{"type", "string"}, {"description", "id or name"}};
    return Json{
        {"type", "object"},
        {"additionalProperties", false},
        {"properties",
         {{"setup", {{"type", "string"}, {"description", "Setup id or name (default: the first)"}}},
          {"view",
           {{"type", "string"},
            {"enum", views},
            {"description",
             "Where the camera looks from, relative to the setup's machine (default iso)"}}},
          {"width", {{"type", "integer"}, {"minimum", kMinSize}, {"maximum", kMaxSize}}},
          {"height", {{"type", "integer"}, {"minimum", kMinSize}, {"maximum", kMaxSize}}},
          {"style",
           {{"type", "string"},
            {"enum", Json::array({"screen", "print"})},
            {"description", "The colours of the 3D view (screen, the default), or a white "
                            "background with dark lines (print)"}}},
          {"part", {{"type", "boolean"}, {"description", "Show the part (default true)"}}},
          {"stock",
           {{"type", "boolean"},
            {"description", "Show the stock (default true; the simulated stock shows anyway)"}}},
          {"fixtures",
           {{"type", "boolean"}, {"description", "Show fixtures and workholding (default true)"}}},
          {"toolpaths",
           {{"type", "string"},
            {"description",
             "\"all\" (every enabled operation of the setup; the default without a simulation), "
             "\"none\" (the default with one), or one enabled operation's id or name (an "
             "operation named \"all\" or \"none\": its id)"}}},
          {"simulation",
           {{"type", "object"},
            {"additionalProperties", false},
            {"description",
             "Show the simulated stock after `move` moves of `operation` (all of them by default; "
             "past the last, the last, with a warning) instead of the stock. `stock` does not "
             "hide it; toolpaths show only when `toolpaths` is given"},
            {"properties",
             {{"operation", ref},
              {"move", {{"type", "integer"}, {"minimum", 0}}},
              {"tool", {{"type", "boolean"}, {"description", "Show the tool (default true)"}}}}},
            {"required", Json::array({"operation"})}}}}}};
}

RenderOptions renderOptionsFromJson(const document::Document& doc, const Json& args) {
    if (!args.is_object()) {
        throw invalid("render takes an object of arguments");
    }
    const Json schema = renderArgsSchema();
    for (const auto& [key, value] : args.items()) {
        if (!schema.at("properties").contains(key)) {
            throw invalid(fmt::format("render has no argument '{}'", key));
        }
    }
    const document::Project& p = doc.project();
    RenderOptions options;
    const document::Setup* setup = nullptr;
    if (const auto it = args.find("setup"); it != args.end()) {
        setup = &setupArg(p, *it);
    } else if (!p.setups.empty()) {
        setup = &p.setups.front();
    }
    if (setup) {
        options.setup = setup->id;
    }
    if (const auto it = args.find("view"); it != args.end()) {
        const std::string name = it->is_string() ? it->get<std::string>() : std::string();
        if (std::none_of(kViews.begin(), kViews.end(),
                         [&](const NamedView& v) { return name == v.name; })) {
            throw invalid(fmt::format("view must be iso, top, bottom, front, back, left or "
                                      "right, not {}",
                                      text(*it)));
        }
        options.view = name;
    }
    options.width = sizeArg(args, "width", options.width);
    options.height = sizeArg(args, "height", options.height);
    if (const auto it = args.find("style"); it != args.end()) {
        if (*it != "screen" && *it != "print") {
            throw invalid(fmt::format("style must be screen or print, not {}", text(*it)));
        }
        options.print = *it == "print";
        if (options.print) {
            options.colors.backgroundTop = 0xFFFFFF;
            options.colors.backgroundBottom = 0xFFFFFF;
            options.colors.lines = 0x202020;
            options.colors.part = 0xDCE0E6;
            options.colors.fixture = 0xA3B1C6;
        }
    }
    options.part = boolArg(args, "part", options.part);
    options.stock = boolArg(args, "stock", options.stock);
    options.fixtures = boolArg(args, "fixtures", options.fixtures);
    bool toolpathsGiven = false;
    if (const auto it = args.find("toolpaths"); it != args.end()) {
        if (!it->is_string()) {
            throw invalid("toolpaths must be \"all\", \"none\" or an operation's id or name");
        }
        const std::string value = it->get<std::string>();
        toolpathsGiven = true;
        if (value == "all" || value == "none") {
            options.toolpaths =
                value == "all" ? RenderOptions::Toolpaths::All : RenderOptions::Toolpaths::None;
        } else {
            if (!setup) {
                throw invalid("toolpaths: the project has no setup");
            }
            options.toolpaths = RenderOptions::Toolpaths::Operation;
            const document::Operation& op = operationArg(*setup, *it, "toolpaths");
            if (!op.enabled) {
                throw invalid(fmt::format("toolpaths: {} is disabled", op.name));
            }
            options.operation = op.id;
        }
    }
    if (const auto it = args.find("simulation"); it != args.end()) {
        if (!it->is_object()) {
            throw invalid("simulation must be an object: {\"operation\", \"move\", \"tool\"}");
        }
        if (!setup) {
            throw invalid("simulation: the project has no setup");
        }
        for (const auto& [key, value] : it->items()) {
            if (key != "operation" && key != "move" && key != "tool") {
                throw invalid(fmt::format("simulation has no argument '{}'", key));
            }
        }
        if (!it->contains("operation")) {
            throw invalid("simulation needs the operation");
        }
        RenderOptions::Simulation simulation;
        const document::Operation& op =
            operationArg(*setup, it->at("operation"), "simulation.operation");
        if (!op.enabled) {
            throw invalid(fmt::format("simulation.operation: {} is disabled", op.name));
        }
        simulation.operation = op.id;
        if (const auto move = it->find("move"); move != it->end()) {
            if (!move->is_number_integer() || move->get<long long>() < 0) {
                throw invalid("simulation.move must be a whole number of moves, 0 or more");
            }
            simulation.move = move->get<std::size_t>();
        }
        simulation.tool = boolArg(*it, "tool", simulation.tool);
        options.simulation = simulation;
        // As in the GUI's simulation: the simulated stock, without the toolpaths over it.
        if (!toolpathsGiven) {
            options.toolpaths = RenderOptions::Toolpaths::None;
        }
    }
    return options;
}

RenderResult render(const document::Document& doc, const RenderOptions& options) {
    RenderResult result;
    result.width = options.width;
    result.height = options.height;
    const document::Project& project = doc.project();
    // None given: the first setup, as RenderOptions says (the models alone when there is none).
    const document::Setup* setup = options.setup            ? project.findSetup(*options.setup)
                                   : project.setups.empty() ? nullptr
                                                            : &project.setups.front();
    if (options.setup && !setup) {
        throw invalid("setup: no such setup");
    }
    result.setup = setup ? std::optional<Uuid>(setup->id) : std::nullopt;

    // What to draw, before the display: a project that cannot be drawn says so wherever it is.
    ProjectSceneOptions sceneOptions;
    sceneOptions.setup = result.setup;
    if (options.toolpaths == RenderOptions::Toolpaths::Operation) {
        sceneOptions.operation = options.operation;
    }
    ProjectScene content = projectScene(doc, sceneOptions);
    std::erase_if(content.models, [&](const SceneModel& m) {
        return m.stock ? !options.stock : m.fixture ? !options.fixtures : !options.part;
    });
    if (!options.stock) {
        content.stock.reset();
    }
    std::vector<ToolpathView> paths;
    CancelToken uncancelled;
    CancelToken& cancel = options.cancel ? *options.cancel : uncancelled;
    if (setup && options.toolpaths != RenderOptions::Toolpaths::None) {
        NullProgress progress;
        for (const auto& op : setup->operations) {
            const bool chosen = options.toolpaths == RenderOptions::Toolpaths::Operation;
            if (!op.enabled || (chosen && op.id != options.operation)) {
                continue;
            }
            try {
                paths.push_back({op.id, document::cachedToolpath(doc, *setup, op, cancel, progress),
                                 setup->wcs.toParent(), chosen});
            } catch (const OperationCancelled&) {
                throw;
            } catch (const std::exception& e) {
                result.warnings.push_back(fmt::format("{}: no toolpath: {}", op.name, e.what()));
            }
        }
    }
    std::optional<SimulationScene> simulation;
    if (options.simulation && setup) {
        document::SimulationOptions simOptions;
        simOptions.compare = false;
        simOptions.lastOperation = options.simulation->operation;
        NullProgress progress;
        auto sim = std::make_shared<const document::SetupSimulation>(
            document::simulateSetup(doc, setup->id, simOptions, cancel, progress));
        for (const auto& w : sim->warnings) {
            result.warnings.push_back(w);
        }
        const auto found =
            std::find_if(sim->operations.begin(), sim->operations.end(), [&](const auto& op) {
                return op.operationId == options.simulation->operation;
            });
        if (found == sim->operations.end()) {
            throw invalid("simulation.operation: the operation was not simulated (see the "
                          "warnings of `simulate`)");
        }
        const document::OperationSimulation& op = *found;
        if (!op.error.empty()) {
            // Its stock would show unchanged, as if it had cut nothing.
            throw invalid(fmt::format(
                "simulation.operation: the operation could not be simulated: {}", op.error));
        }
        SimFrameRequest request;
        request.sim = sim;
        request.target.op = static_cast<int>(found - sim->operations.begin());
        const std::size_t moves = op.toolpath.moves.size();
        request.target.move = std::min(options.simulation->move.value_or(moves), moves);
        if (options.simulation->move && *options.simulation->move > moves) {
            const document::Operation* named = project.findOperation(op.operationId);
            result.warnings.push_back(
                fmt::format("simulation.move: {} has {} moves; shown after the last",
                            named ? named->name : std::string("the operation"), moves));
        }
        const sim::Rgb stockColour{static_cast<std::uint8_t>((options.colors.stock >> 16) & 0xFF),
                                   static_cast<std::uint8_t>((options.colors.stock >> 8) & 0xFF),
                                   static_cast<std::uint8_t>(options.colors.stock & 0xFF)};
        request.stockColour = stockColour;
        sim::StockDisplay display(simulationDisplayOptions(stockColour));
        const SimFrame frame = simulationFrame(request, display);
        SimulationScene scene;
        scene.stock = frame.chunks;
        scene.wcsToProject = setup->wcs.toParent();
        scene.showModels = options.part;
        scene.showFixtures = options.fixtures;
        scene.showToolpaths = !paths.empty();
        if (options.simulation->tool) {
            if (op.tool) {
                scene.tool = op.tool;
            } else if (!op.insert.isEmpty()) {
                scene.insert = std::shared_ptr<const geom2d::Polyline>(sim, &op.insert);
                scene.insertThickness = op.insertThickness;
                scene.toolParts = std::shared_ptr<const std::vector<tooling::TurningToolPart>>(
                    sim, &op.toolParts);
            }
            std::tie(scene.toolTip, scene.toolAxis) =
                toolPoseAt(op, moveStarts(op.toolpath), request.target);
        }
        for (const auto& o : sim->operations) {
            for (const auto& c : o.collisions) {
                scene.collisions.push_back(c.position);
            }
            for (const auto& c : o.fixtureCollisions) {
                scene.collisions.push_back(c.position);
            }
            for (const auto& c : o.machineCollisions) {
                scene.collisions.push_back(c.position);
            }
        }
        simulation = std::move(scene);
    }

    sendMessagesToStderr();
    occ::handle<Aspect_DisplayConnection> display;
    try {
        display = new Aspect_DisplayConnection();
    } catch (const Standard_Failure& e) {
        throw RenderUnavailable(RenderUnavailable::Reason::NoDisplay,
                                fmt::format("render needs a display, and none can be opened "
                                            "({}): run it under xvfb-run, or where there is one",
                                            e.what()));
    }
    // The view, removed from its viewer however this ends: the MCP server lives on. The viewer is
    // declared first so that it outlives the view (a view keeps a plain pointer to its viewer,
    // and Remove() calls it).
    occ::handle<V3d_Viewer> viewer;
    occ::handle<V3d_View> view;
    struct ViewRemover {
        occ::handle<V3d_View>& view;
        ~ViewRemover() {
            if (!view.IsNull()) {
                try {
                    view->Remove();
                } catch (const Standard_Failure&) {
                    // nothing more to free
                }
            }
        }
    } remover{view};
    const auto noOpenGL = [](const Standard_Failure& e) {
        return RenderUnavailable(RenderUnavailable::Reason::NoOpenGL,
                                 fmt::format("OpenGL cannot draw here: {}", e.what()));
    };
    try {
        occ::handle<OpenGl_GraphicDriver> driver = new OpenGl_GraphicDriver(display, true);
        viewer = makeViewer(driver);
        view = viewer->CreateView();
        view->SetWindow(offscreenWindow(display, options.width, options.height));
        styleView(view, options.colors);
        // OpenCASCADE draws with OpenGL 2.1 or later; an older driver (Windows' own "GDI
        // Generic", where there is no graphics driver) draws the background alone.
        const occ::handle<OpenGl_Context>& context = driver->GetSharedContext();
        if (context.IsNull() || !context->IsGlGreaterEqual(2, 1)) {
            throw RenderUnavailable(
                RenderUnavailable::Reason::NoOpenGL,
                fmt::format("OpenGL cannot draw here: the driver has OpenGL {}.{}, and render "
                            "needs 2.1 or later",
                            context.IsNull() ? 0 : context->VersionMajor(),
                            context.IsNull() ? 0 : context->VersionMinor()));
        }
    } catch (const Standard_Failure& e) {
        throw noOpenGL(e);
    }
    // The scene: a failure here is the project's or a bug, not OpenGL's.
    Scene scene(viewer);
    try {
        scene.setColors(options.colors);
        const auto named = std::find_if(kViews.begin(), kViews.end(),
                                        [&](const NamedView& v) { return options.view == v.name; });
        lookFromWorld(*view->Camera(), content.frame * content.standing,
                      named == kViews.end() ? kViews.front().eye() : named->eye());
        // Framed as the GUI frames a project it opens: on the models, stock and WCS, before the
        // toolpaths come (they may run past the edges, as they do there). With none of those
        // shown (a triad alone is too small to frame), on what is.
        scene.setModels(content.models);
        scene.setStock(content.stock, content.stockLeft);
        scene.setWcs(content.wcs);
        scene.setToolAxis(content.toolAxis);
        const bool framed = !content.models.empty() || content.stock.has_value();
        if (framed) {
            view->FitAll(0.05, false);
            if (options.print) {
                if (content.stock && !content.stockLeft && !simulation) {
                    const gp_Dir seen = view->Camera()->Direction();
                    scene.setRoundStockOutline(*content.stock, Vec3(seen.X(), seen.Y(), seen.Z()));
                }
                fitWithTriad(*view, content.wcs);
                const double shorter = std::min(options.width, options.height);
                scene.setWcs(content.wcs, kPrintAxis * view->Camera()->Scale(),
                             kPrintLabel * shorter);
            }
        }
        scene.setToolpaths(paths);
        if (simulation) {
            scene.setSimulation(simulation);
        }
        if (!framed) {
            view->FitAll(0.05, false);
        }
    } catch (const Standard_Failure& e) {
        throw Error(ErrorCode::Internal, fmt::format("the scene could not be drawn: {}", e.what()));
    }
    Image_PixMap image;
    try {
        if (!view->ToPixMap(image, options.width, options.height) ||
            image.Width() != static_cast<std::size_t>(options.width) ||
            image.Height() != static_cast<std::size_t>(options.height)) {
            throw RenderUnavailable(RenderUnavailable::Reason::NoOpenGL,
                                    "the OpenGL driver could not draw the picture offscreen");
        }
    } catch (const Standard_Failure& e) {
        throw noOpenGL(e);
    }
    if (image.Format() != Image_Format_RGB) {
        throw Error(ErrorCode::Internal, "the picture came back in an unexpected format");
    }
    // Row(0) is the top row whichever way the image is stored.
    const std::size_t rowBytes = static_cast<std::size_t>(options.width) * 3;
    std::vector<std::uint8_t> rgb(rowBytes * static_cast<std::size_t>(options.height));
    for (std::size_t row = 0; row < image.Height(); ++row) {
        std::memcpy(rgb.data() + row * rowBytes, image.Row(row), rowBytes);
    }
    result.png = encodePng(rgb, options.width, options.height);
    return result;
}

} // namespace ocam::view
