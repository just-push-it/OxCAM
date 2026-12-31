// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ReleaseSignature.hpp"

#include <ocam/foundation/Error.hpp>

#include <sodium.h>

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

namespace ocam::gui {
namespace {

// minisign's file format (https://jedisct1.github.io/minisign/): both start with a two-letter
// algorithm and the key's 8-byte number, then the key or the signature.
constexpr std::size_t kHead = 10;
constexpr std::size_t kNumberAt = 2;
constexpr std::string_view kTrusted = "trusted comment: ";

using Bytes = std::vector<unsigned char>;

[[noreturn]] void fail(const std::string& why) {
    throw Error(ErrorCode::Parse, why);
}

const unsigned char* bytes(std::string_view s) {
    return reinterpret_cast<const unsigned char*>(s.data());
}

/// The next line of `text`, without its end; `text` moves on.
std::string_view takeLine(std::string_view& text) {
    const auto end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    if (line.ends_with('\r')) {
        line.remove_suffix(1);
    }
    return line;
}

/// Exactly `size` bytes of base64, or nullopt.
std::optional<Bytes> decode(std::string_view base64, std::size_t size) {
    Bytes out(size);
    std::size_t length = 0;
    const char* end = nullptr;
    if (sodium_base642bin(out.data(), out.size(), base64.data(), base64.size(), nullptr, &length,
                          &end, sodium_base64_VARIANT_ORIGINAL) != 0 ||
        length != size || end != base64.data() + base64.size()) {
        return std::nullopt;
    }
    return out;
}

} // namespace

std::string verifyMinisign(std::string_view data, std::string_view signature,
                           std::string_view publicKey) {
    if (sodium_init() < 0) {
        throw Error(ErrorCode::Internal, "The signature cannot be checked: libsodium failed.");
    }
    const auto key = decode(publicKey, kHead + crypto_sign_PUBLICKEYBYTES);
    if (!key || (*key)[0] != 'E' || (*key)[1] != 'd') {
        throw Error(ErrorCode::Internal, "OxCAM's own public key is damaged.");
    }

    std::string_view rest = signature;
    const std::string_view untrusted = takeLine(rest);
    const auto signedPart = decode(takeLine(rest), kHead + crypto_sign_BYTES);
    const std::string_view commentLine = takeLine(rest);
    const auto commentSignature = decode(takeLine(rest), crypto_sign_BYTES);
    if (!untrusted.starts_with("untrusted comment:") || !signedPart ||
        !commentLine.starts_with(kTrusted) || !commentSignature) {
        fail("The signature of the release's hashes (SHA256SUMS.minisig) is damaged.");
    }
    if ((*signedPart)[0] != 'E' || (*signedPart)[1] != 'D') {
        fail("The signature of the release's hashes is of a kind OxCAM does not accept.");
    }
    if (!std::equal(key->begin() + kNumberAt, key->begin() + kHead,
                    signedPart->begin() + kNumberAt)) {
        fail("The release's hashes are signed with another key than OxCAM's.");
    }

    const unsigned char* publicBytes = key->data() + kHead;
    const unsigned char* signatureBytes = signedPart->data() + kHead;
    std::array<unsigned char, crypto_generichash_BYTES_MAX> hash{};
    crypto_generichash(hash.data(), hash.size(), bytes(data), data.size(), nullptr, 0);
    if (crypto_sign_verify_detached(signatureBytes, hash.data(), hash.size(), publicBytes) != 0) {
        fail("The release's hashes do not match their signature.");
    }
    // The second signature covers the first one and the trusted comment.
    const std::string_view comment = commentLine.substr(kTrusted.size());
    Bytes signedComment(signatureBytes, signatureBytes + crypto_sign_BYTES);
    signedComment.insert(signedComment.end(), comment.begin(), comment.end());
    if (crypto_sign_verify_detached(commentSignature->data(), signedComment.data(),
                                    signedComment.size(), publicBytes) != 0) {
        fail("The comment in the signature of the release's hashes was changed.");
    }
    return std::string(comment);
}

std::string signedHash(std::string_view sha256Sums, std::string_view signature,
                       std::string_view publicKey, std::string_view version,
                       std::string_view fileName) {
    const std::string comment = verifyMinisign(sha256Sums, signature, publicKey);
    if (comment != "OxCAM " + std::string(version)) {
        fail("The signed hashes are for \"" + comment + "\", not for OxCAM " +
             std::string(version) + ".");
    }
    // sha256sum's format: 64 hex digits, a space, a space or '*', the name.
    constexpr std::size_t kHex = 64;
    std::string found;
    while (!sha256Sums.empty()) {
        const std::string_view line = takeLine(sha256Sums);
        if (line.size() <= kHex + 2 || line.substr(kHex + 2) != fileName) {
            continue;
        }
        const std::string_view hex = line.substr(0, kHex);
        const bool valid = line[kHex] == ' ' && (line[kHex + 1] == ' ' || line[kHex + 1] == '*') &&
                           hex.find_first_not_of("0123456789abcdef") == std::string_view::npos;
        if (!valid || !found.empty()) {
            fail("The release's hashes list " + std::string(fileName) + " wrongly.");
        }
        found = hex;
    }
    if (found.empty()) {
        fail("The release's hashes do not list " + std::string(fileName) + ".");
    }
    return found;
}

} // namespace ocam::gui
