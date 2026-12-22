// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Signs a release's hashes as minisign does, with a key made on the spot: what the update tests
// check OxCAM's verification with. Never the project's key, and never in the programs.

#pragma once

#include <sodium.h>

#include <array>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ocam::gui::test {

class ReleaseSigner {
public:
    ReleaseSigner() {
        if (sodium_init() < 0) {
            throw std::runtime_error("libsodium did not start");
        }
        crypto_sign_keypair(public_.data(), secret_.data());
        randombytes_buf(number_.data(), number_.size());
    }

    /// The base64 line of the .pub file.
    std::string publicKey() const { return base64("Ed" + text(number_) + text(public_)); }

    /// The .minisig file of `data`.
    std::string sign(std::string_view data, std::string_view trustedComment) const {
        std::array<unsigned char, crypto_generichash_BYTES_MAX> hash{};
        crypto_generichash(hash.data(), hash.size(),
                           reinterpret_cast<const unsigned char*>(data.data()), data.size(),
                           nullptr, 0);
        const std::string signature = signedBytes(text(hash));
        const std::string comment(trustedComment);
        return "untrusted comment: test\n" + base64("ED" + text(number_) + signature) +
               "\ntrusted comment: " + comment + "\n" + base64(signedBytes(signature + comment)) +
               "\n";
    }

private:
    template <std::size_t N> static std::string text(const std::array<unsigned char, N>& bytes) {
        return {bytes.begin(), bytes.end()};
    }
    static std::string base64(const std::string& bytes) {
        std::string out(sodium_base64_ENCODED_LEN(bytes.size(), sodium_base64_VARIANT_ORIGINAL),
                        '\0');
        sodium_bin2base64(out.data(), out.size(),
                          reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(),
                          sodium_base64_VARIANT_ORIGINAL);
        out.pop_back(); // the terminator
        return out;
    }
    std::string signedBytes(const std::string& message) const {
        std::array<unsigned char, crypto_sign_BYTES> signature{};
        crypto_sign_detached(signature.data(), nullptr,
                             reinterpret_cast<const unsigned char*>(message.data()), message.size(),
                             secret_.data());
        return text(signature);
    }

    std::array<unsigned char, crypto_sign_PUBLICKEYBYTES> public_{};
    std::array<unsigned char, crypto_sign_SECRETKEYBYTES> secret_{};
    std::array<unsigned char, 8> number_{};
};

} // namespace ocam::gui::test
