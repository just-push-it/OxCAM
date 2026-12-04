// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// oxcam-png-check <a.png> [--compare <b.png>] [--ignore-lower-left <pixels>]
// Prints what the render tests check, one "name: value" per line:
//   size: <width> x <height>
//   colours: <distinct colours>
//   drawn: <percent of pixels unlike their row's background (the left edge's colour)>%
//   difference: <mean absolute difference per channel, 0..255> (with --compare; pictures of
//               the same size; a square in the lower left left out, where the GUI's view cube is)
//   differing: <percent of those pixels off by more than 32 in a channel>%
// oxcam-png-check --decode-base64 <in.txt> <out.png> writes the bytes base64 text holds (an MCP
// image's data).
// Exit code 0, or 1 with a message when a file is not an 8-bit RGB or RGBA PNG. A binary PPM
// (P6) reads too: OpenCASCADE saves the GUI's screenshots as one where it has no PNG writer.

#include <miniz.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgb; ///< Rows top-down, 3 bytes a pixel.
    const std::uint8_t* at(int x, int y) const {
        return rgb.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                             static_cast<std::size_t>(x)) *
                                3;
    }
};

std::uint32_t bigEndian(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) |
           std::uint32_t{p[3]};
}

int paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

/// A binary PPM (P6, maximum 255): "P6", width, height and maximum, whitespace apart, then one
/// whitespace character and the pixels.
Image readPpm(const std::string& path, const std::vector<std::uint8_t>& file) {
    std::size_t at = 2;
    int fields[3] = {0, 0, 0};
    for (int& field : fields) {
        while (at < file.size() && (std::isspace(file[at]) || file[at] == '#')) {
            if (file[at] == '#') {
                while (at < file.size() && file[at] != '\n') {
                    ++at;
                }
            } else {
                ++at;
            }
        }
        while (at < file.size() && std::isdigit(file[at])) {
            field = field * 10 + (file[at++] - '0');
        }
    }
    ++at;
    Image image;
    image.width = fields[0];
    image.height = fields[1];
    const std::size_t size =
        static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 3;
    if (fields[2] != 255 || image.width <= 0 || image.height <= 0 || at + size > file.size()) {
        throw std::runtime_error(path + ": not an 8-bit binary PPM");
    }
    image.rgb.assign(file.begin() + static_cast<std::ptrdiff_t>(at),
                     file.begin() + static_cast<std::ptrdiff_t>(at + size));
    return image;
}

Image readImage(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> file((std::istreambuf_iterator<char>(in)),
                                         std::istreambuf_iterator<char>());
    if (file.size() > 2 && file[0] == 'P' && file[1] == '6') {
        return readPpm(path, file);
    }
    static const std::uint8_t kSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (file.size() < 8 || !std::equal(kSignature, kSignature + 8, file.begin())) {
        throw std::runtime_error(path + " is not a PNG");
    }
    Image image;
    int channels = 0;
    std::vector<std::uint8_t> compressed;
    for (std::size_t at = 8; at + 12 <= file.size();) {
        const std::uint32_t length = bigEndian(&file[at]);
        const std::string type(reinterpret_cast<const char*>(&file[at + 4]), 4);
        const std::uint8_t* data = &file[at + 8];
        if (at + 12 + length > file.size()) {
            throw std::runtime_error(path + ": a chunk runs past the end");
        }
        if (type == "IHDR") {
            if (length != 13) {
                throw std::runtime_error(path + ": IHDR is not 13 bytes");
            }
            image.width = static_cast<int>(bigEndian(data));
            image.height = static_cast<int>(bigEndian(data + 4));
            const int depth = data[8];
            const int colour = data[9];
            if (depth != 8 || (colour != 2 && colour != 6) || data[12] != 0) {
                throw std::runtime_error(path + ": not an 8-bit RGB or RGBA PNG without interlace");
            }
            channels = colour == 2 ? 3 : 4;
        } else if (type == "IDAT") {
            compressed.insert(compressed.end(), data, data + length);
        } else if (type == "IEND") {
            break;
        }
        at += 12 + length;
    }
    std::size_t size = 0;
    void* raw = tinfl_decompress_mem_to_heap(compressed.data(), compressed.size(), &size,
                                             TINFL_FLAG_PARSE_ZLIB_HEADER);
    const auto stride = static_cast<std::size_t>(image.width) * static_cast<std::size_t>(channels);
    if (!raw || channels == 0 || size != (stride + 1) * static_cast<std::size_t>(image.height)) {
        mz_free(raw);
        throw std::runtime_error(path + ": the image data does not unpack");
    }
    const auto* bytes = static_cast<const std::uint8_t*>(raw);
    std::vector<std::uint8_t> previous(stride, 0);
    std::vector<std::uint8_t> row(stride);
    image.rgb.reserve(static_cast<std::size_t>(image.width) *
                      static_cast<std::size_t>(image.height) * 3);
    for (int y = 0; y < image.height; ++y) {
        const std::uint8_t* line = bytes + static_cast<std::size_t>(y) * (stride + 1);
        const int filter = line[0];
        for (std::size_t i = 0; i < stride; ++i) {
            const int a = i >= static_cast<std::size_t>(channels)
                              ? row[i - static_cast<std::size_t>(channels)]
                              : 0;
            const int b = previous[i];
            const int c = i >= static_cast<std::size_t>(channels)
                              ? previous[i - static_cast<std::size_t>(channels)]
                              : 0;
            const int x = line[1 + i];
            const int predicted = filter == 1   ? a
                                  : filter == 2 ? b
                                  : filter == 3 ? (a + b) / 2
                                  : filter == 4 ? paeth(a, b, c)
                                                : 0;
            row[i] = static_cast<std::uint8_t>((x + predicted) & 0xFF);
        }
        for (int x = 0; x < image.width; ++x) {
            const std::size_t p = static_cast<std::size_t>(x) * static_cast<std::size_t>(channels);
            image.rgb.insert(image.rgb.end(), row.begin() + static_cast<std::ptrdiff_t>(p),
                             row.begin() + static_cast<std::ptrdiff_t>(p + 3));
        }
        previous = row;
    }
    mz_free(raw);
    return image;
}

/// The bytes of base64 text (whitespace skipped); throws on anything else.
std::vector<std::uint8_t> decodeBase64(const std::string& text) {
    static const std::string alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<std::uint8_t> bytes;
    std::uint32_t bits = 0;
    int count = 0;
    for (const char c : text) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            continue;
        }
        if (c == '=') {
            break;
        }
        const std::size_t value = alphabet.find(c);
        if (value == std::string::npos) {
            throw std::runtime_error("not base64 text");
        }
        bits = ((bits << 6) | static_cast<std::uint32_t>(value)) & 0xFFFFFFu;
        count += 6;
        if (count >= 8) {
            count -= 8;
            bytes.push_back(static_cast<std::uint8_t>((bits >> count) & 0xFF));
        }
    }
    return bytes;
}

int decodeFile(const std::string& in, const std::string& out) {
    std::ifstream input(in, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot read " + in);
    }
    const std::string text((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
    const std::vector<std::uint8_t> bytes = decodeBase64(text);
    std::ofstream output(out, std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    if (!output) {
        throw std::runtime_error("cannot write " + out);
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "--decode-base64") {
        try {
            return decodeFile(argv[2], argv[3]);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 1;
        }
    }
    if (argc < 2) {
        std::fprintf(stderr, "usage: oxcam-png-check <a.png> [--compare <b.png>] "
                             "[--ignore-lower-left <pixels>]\n");
        return 1;
    }
    try {
        const Image a = readImage(argv[1]);
        std::string other;
        int ignore = 0;
        for (int i = 2; i + 1 < argc; i += 2) {
            const std::string option = argv[i];
            if (option == "--compare") {
                other = argv[i + 1];
            } else if (option == "--ignore-lower-left") {
                ignore = std::atoi(argv[i + 1]);
            }
        }
        std::set<std::uint32_t> colours;
        std::size_t drawn = 0;
        for (int y = 0; y < a.height; ++y) {
            const std::uint8_t* background = a.at(0, y);
            for (int x = 0; x < a.width; ++x) {
                const std::uint8_t* p = a.at(x, y);
                colours.insert((std::uint32_t{p[0]} << 16) | (std::uint32_t{p[1]} << 8) | p[2]);
                int far = 0;
                for (int k = 0; k < 3; ++k) {
                    far = std::max(far, std::abs(p[k] - background[k]));
                }
                drawn += far > 8 ? 1 : 0;
            }
        }
        std::printf("size: %d x %d\n", a.width, a.height);
        std::printf("colours: %zu\n", colours.size());
        std::printf("drawn: %.2f%%\n",
                    100.0 * static_cast<double>(drawn) / (static_cast<double>(a.width) * a.height));
        if (!other.empty()) {
            const Image b = readImage(other);
            if (b.width != a.width || b.height != a.height) {
                std::printf("difference: sizes differ (%d x %d)\n", b.width, b.height);
                return 0;
            }
            double sum = 0.0;
            std::size_t count = 0;
            std::size_t pixels = 0;
            std::size_t differing = 0;
            for (int y = 0; y < a.height; ++y) {
                for (int x = 0; x < a.width; ++x) {
                    if (x < ignore && y >= a.height - ignore) {
                        continue;
                    }
                    int far = 0;
                    for (int k = 0; k < 3; ++k) {
                        const int d = std::abs(a.at(x, y)[k] - b.at(x, y)[k]);
                        sum += d;
                        far = std::max(far, d);
                    }
                    count += 3;
                    ++pixels;
                    differing += far > 32 ? 1 : 0;
                }
            }
            std::printf("difference: %.3f\n", count ? sum / static_cast<double>(count) : 0.0);
            std::printf("differing: %.2f%%\n", pixels ? 100.0 * static_cast<double>(differing) /
                                                            static_cast<double>(pixels)
                                                      : 0.0);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    return 0;
}
