// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Colours added to the text of a STEP assembly OpenCASCADE's writer made (a fixture), for the
// tests of files with entries that OpenCASCADE cannot read (#555).

#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

namespace ocam::test {

/// A STEP file's text.
struct StepText {
    std::string text;

    explicit StepText(const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    /// Adds entries ("#9001=...;") at the end of the data section.
    void add(const std::string& entries) {
        const std::size_t end = text.find("ENDSEC;", text.find("DATA;"));
        if (end == std::string::npos) {
            throw std::runtime_error("no data section");
        }
        text.insert(end, entries);
    }
};

/// Where a component's shape and its place in the assembly are in the file: entity numbers.
struct StepComponent {
    std::string shape;     // its shape representation
    std::string solid;     // the solid in it
    std::string placement; // the relationship with a transformation that places it
};

/// The components of one solid each, in the file's order.
inline std::vector<StepComponent> stepComponents(const std::string& text) {
    static const std::regex placed(
        R"((#\d+)\s*=\s*\(\s*REPRESENTATION_RELATIONSHIP\('[^']*','[^']*',(#\d+),#\d+\)\s*)"
        R"(REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION)");
    std::vector<StepComponent> out;
    for (std::sregex_iterator it(text.begin(), text.end(), placed), end; it != end; ++it) {
        const std::string shape = (*it)[2];
        const std::regex solid(
            shape + R"(\s*=\s*ADVANCED_BREP_SHAPE_REPRESENTATION\('[^']*',\(#\d+,(#\d+)\))");
        if (std::smatch m; std::regex_search(text, m, solid)) {
            out.push_back({shape, m[1], (*it)[1]});
        }
    }
    return out;
}

/// The assembly with its parts grey and the second one made red in the assembly, as Autodesk's
/// translator writes it: the context of the red style is the component's placement, which
/// OpenCASCADE does not take for one. The part keeps its own grey.
inline StepText colouredInAssembly(const std::filesystem::path& file) {
    StepText step(file);
    const auto components = stepComponents(step.text);
    if (components.size() < 2) {
        throw std::runtime_error("no assembly of solids");
    }
    std::string entries;
    const auto style = [&](int first, const std::string& colour) {
        const auto n = [first](int i) {
            return "#" + std::to_string(first + i);
        };
        entries += n(0) + "=COLOUR_RGB(''," + colour + ");\n" +            //
                   n(1) + "=FILL_AREA_STYLE_COLOUR(''," + n(0) + ");\n" +  //
                   n(2) + "=FILL_AREA_STYLE('',(" + n(1) + "));\n" +       //
                   n(3) + "=SURFACE_STYLE_FILL_AREA(" + n(2) + ");\n" +    //
                   n(4) + "=SURFACE_SIDE_STYLE('',(" + n(3) + "));\n" +    //
                   n(5) + "=SURFACE_STYLE_USAGE(.BOTH.," + n(4) + ");\n" + //
                   n(6) + "=PRESENTATION_STYLE_ASSIGNMENT((" + n(5) + "));\n";
    };
    style(9000, "0.5,0.5,0.5");
    style(9010, "1.,0.,0.");
    for (std::size_t i = 0; i < components.size(); ++i) {
        entries += "#" + std::to_string(9020 + i) + "=STYLED_ITEM('',(#9006)," +
                   components[i].solid + ");\n";
    }
    const StepComponent& red = components[1];
    entries += "#9030=CONTEXT_DEPENDENT_OVER_RIDING_STYLED_ITEM('',(#9016)," + red.shape +
               ",#9021,(" + red.placement + "));\n";
    step.add(entries);
    return step;
}

/// A file with `text`, removed when this goes.
class TemporaryStep {
public:
    TemporaryStep(const std::string& name, const std::string& text)
        : path_(std::filesystem::temp_directory_path() / name) {
        std::ofstream(path_, std::ios::binary) << text;
    }
    ~TemporaryStep() {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }
    TemporaryStep(const TemporaryStep&) = delete;
    TemporaryStep& operator=(const TemporaryStep&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace ocam::test
