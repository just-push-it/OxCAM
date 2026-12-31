// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The hashes published with a release (SHA256SUMS) and their signature (SHA256SUMS.minisig, made
// with minisign and an Ed25519 key), docs/design-log/0131-installer-and-updates.md.

#pragma once

#include <string>
#include <string_view>

namespace ocam::gui {

/// Checks `signature`, a minisign signature file, over `data` with `publicKey`, the base64 line
/// of a minisign public key. Returns the signature's trusted comment, which is signed too.
/// Throws ocam::Error saying what is wrong. Only prehashed Ed25519 signatures ("ED") are taken.
std::string verifyMinisign(std::string_view data, std::string_view signature,
                           std::string_view publicKey);

/// The SHA-256 (lowercase hex) that release `version`'s signed hashes give for `fileName`.
/// Throws ocam::Error when the signature is wrong, when it is not that release's (its trusted
/// comment is "OxCAM <version>"), or when the file is not listed exactly once.
std::string signedHash(std::string_view sha256Sums, std::string_view signature,
                       std::string_view publicKey, std::string_view version,
                       std::string_view fileName);

} // namespace ocam::gui
