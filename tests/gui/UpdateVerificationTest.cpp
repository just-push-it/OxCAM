// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What an update is checked with: the signature on a release's hashes and, on Windows, the
// publisher's signature on the installer (DL-0131).

#include "AppUpdate.hpp"
#include "ReleaseSignature.hpp"
#include "ReleaseSigner.hpp"
#include "UpdateSystem.hpp"

#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <QFile>
#include <QTemporaryDir>
#include <string>

using namespace ocam;
using namespace ocam::gui;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

// Made by minisign 0.12 with a throwaway key that no longer exists.
const std::string kKey = "RWSzJ5R6E4SO7kVhy065Hx9gYo7kmf3cJGvyX+EQQwMRfx88e338QLnf";
const std::string kInstaller = "OxCAM-0.6.0-Windows-AMD64-setup.exe";
const std::string kInstallerHash =
    "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb";
const std::string kSums = "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb  "
                          "OxCAM-0.6.0-Windows-AMD64-setup.exe\n"
                          "3e23e8160039594a33894f6564e1b1348bbd7a0088d42c4acb73eeaed59c009d  "
                          "OxCAM-0.6.0-Windows-AMD64.zip\n";
const std::string kSignature =
    "untrusted comment: signature from minisign secret key\n"
    "RUSzJ5R6E4SO7hid0g1vKNatxY9T8qpaQRvXPwm4s4pWxGTFNmi6qcIIMtAdwI1NH1ipz8aoPm43DJgbATroTEfXMNST8l"
    "+Ugwg=\n"
    "trusted comment: OxCAM 0.6.0\n"
    "OBPZRjlj76IZdmO3jqHp8uCLvOqCaVgn74D8iuWYkPU1LC+o6H5nFnrMBFc41T2Kva6/GJSLZpYEfKc+1nCeCg==\n";
// The same with `minisign -l`: the old kind, over the file instead of its hash.
const std::string kLegacySignature =
    "untrusted comment: signature from minisign secret key\n"
    "RWSzJ5R6E4SO7txID1vxeZSRV/CzO5Obk4jgJDOFRDeTj99tuJyCDzHUN0mpUKpZ6MLMclK/oWBTlh+zlg/"
    "BU301FmsQLC53"
    "8gg=\n"
    "trusted comment: OxCAM 0.6.0\n"
    "yc+D/c+ZSezcZLO9pa26ZrTXIQulgVocrDwqa8psNRKA6EGdobzbejUVfS8urX2+LORmfydlxOtAjuOMMi1kBA==\n";

std::string replaced(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

} // namespace

TEST_CASE("a signature made by minisign is good", "[update]") {
    CHECK(verifyMinisign(kSums, kSignature, kKey) == "OxCAM 0.6.0");
    CHECK(signedHash(kSums, kSignature, kKey, "0.6.0", kInstaller) == kInstallerHash);
    // Line ends of a file saved on Windows, and no line end at the end.
    std::string crlf;
    for (const char c : kSignature) {
        crlf += c == '\n' ? "\r\n" : std::string(1, c);
    }
    CHECK(verifyMinisign(kSums, crlf, kKey) == "OxCAM 0.6.0");
    CHECK(verifyMinisign(kSums, kSignature.substr(0, kSignature.size() - 1), kKey) ==
          "OxCAM 0.6.0");
}

TEST_CASE("changed hashes, comments and signatures are refused", "[update]") {
    const auto refused = [](const std::string& sums, const std::string& signature,
                            const std::string& why) {
        CHECK_THROWS_MATCHES(signedHash(sums, signature, kKey, "0.6.0", kInstaller), Error,
                             MessageMatches(ContainsSubstring(why)));
    };
    refused(replaced(kSums, "ca97", "ca98"), kSignature, "do not match their signature");
    refused(kSums + "\n", kSignature, "do not match their signature");
    refused("", kSignature, "do not match their signature");
    refused(kSums, replaced(kSignature, "OxCAM 0.6.0", "OxCAM 0.7.0"), "comment");
    refused(kSums, replaced(kSignature, "7hid", "7hie"), "do not match their signature");
    refused(kSums, kLegacySignature, "of a kind");
    refused(kSums, "", "damaged");
    refused(kSums, "<html>Not found</html>", "damaged");
    refused(kSums, replaced(kSignature, "Ugwg=", "Ugw"), "damaged");
    refused(kSums, kSignature.substr(0, kSignature.find("OBPZ")), "damaged");
    // Every byte of the signature line counts.
    const auto line = kSignature.find('\n') + 1;
    for (std::size_t i = line; i < kSignature.find('\n', line) - 1; ++i) {
        std::string changed = kSignature;
        changed[i] = changed[i] == 'A' ? 'B' : 'A';
        CHECK_THROWS_AS(verifyMinisign(kSums, changed, kKey), Error);
    }
}

TEST_CASE("another key's signature is refused", "[update]") {
    const test::ReleaseSigner other;
    const std::string signature = other.sign(kSums, "OxCAM 0.6.0");
    CHECK(verifyMinisign(kSums, signature, other.publicKey()) == "OxCAM 0.6.0");
    CHECK_THROWS_MATCHES(verifyMinisign(kSums, signature, kKey), Error,
                         MessageMatches(ContainsSubstring("another key")));
    CHECK_THROWS_AS(verifyMinisign(kSums, kSignature, ""), Error);
    CHECK_THROWS_AS(verifyMinisign(kSums, kSignature, "not a key"), Error);
}

TEST_CASE("signed hashes of another release, or without the file, are refused", "[update]") {
    CHECK_THROWS_MATCHES(signedHash(kSums, kSignature, kKey, "0.7.0", kInstaller), Error,
                         MessageMatches(ContainsSubstring("not for OxCAM 0.7.0")));
    CHECK_THROWS_MATCHES(signedHash(kSums, kSignature, kKey, "0.6.0", "other.exe"), Error,
                         MessageMatches(ContainsSubstring("do not list other.exe")));
    const test::ReleaseSigner signer;
    const auto refused = [&](const std::string& sums, const std::string& why) {
        CHECK_THROWS_MATCHES(signedHash(sums, signer.sign(sums, "OxCAM 0.6.0"), signer.publicKey(),
                                        "0.6.0", kInstaller),
                             Error, MessageMatches(ContainsSubstring(why)));
    };
    refused(kSums + kSums, "wrongly"); // twice
    refused("xyz  " + kInstaller + "\n", "do not list");
    refused(replaced(kSums, "ca97", "CA97"), "wrongly");
    refused(replaced(kSums, "  OxCAM", "  ./OxCAM"), "do not list");
}

TEST_CASE("OxCAM installs nothing until the project has its keys", "[update]") {
    // Fails the day both are filled in (AppUpdate.cpp): then check a real release instead.
    CHECK_FALSE(updateIdentity());
}

#ifdef _WIN32
// The compiler is a program with an embedded signature on every machine that builds this.
TEST_CASE("the publisher's signature on Windows", "[update]") {
    const UpdateSystem system = updateSystem();
    const QString compiler = QString::fromUtf8(OCAM_SIGNED_PROGRAM);
    const QString codeSigning = QStringLiteral("1.3.6.1.5.5.7.3.3");
    const Publisher microsoft{QStringLiteral("Microsoft Corporation"), codeSigning};
    const auto problem = [&](const QString& file, const Publisher& publisher) {
        return system.checkPublisher(file, publisher).toStdString();
    };
    CHECK(problem(compiler, microsoft) == "");
    CHECK_THAT(problem(compiler, {QStringLiteral("Microsoft"), codeSigning}),
               ContainsSubstring("signed by \"Microsoft Corporation\""));
    CHECK_THAT(problem(compiler, {microsoft.name, QStringLiteral("1.3.6.1.4.1.311.97.1.2.3")}),
               ContainsSubstring("is not OxCAM's"));
    // Nothing to compare with is never good.
    CHECK(problem(compiler, {microsoft.name, {}}) != "");
    CHECK(problem(compiler, {{}, codeSigning}) != "");

    QTemporaryDir folder;
    const QString copy = folder.filePath(QStringLiteral("signed.exe"));
    REQUIRE(QFile::copy(compiler, copy));
    CHECK(problem(copy, microsoft) == "");
    {
        // While locked nobody can change, replace or delete it, and it can still be checked.
        const auto lock = system.lock(copy);
        REQUIRE(lock);
        QFile file(copy);
        CHECK_FALSE(file.open(QIODevice::ReadWrite));
        CHECK_FALSE(QFile::remove(copy));
        CHECK_FALSE(QFile::rename(copy, copy + QStringLiteral(".old")));
        CHECK(problem(copy, microsoft) == "");
    }
    {
        QFile file(copy);
        file.setPermissions(file.permissions() | QFileDevice::WriteUser);
        REQUIRE(file.open(QIODevice::ReadWrite));
        const qint64 middle = file.size() / 2;
        file.seek(middle);
        const char byte = static_cast<char>(file.peek(1).at(0) ^ 1);
        file.write(&byte, 1);
    }
    CHECK_THAT(problem(copy, microsoft), ContainsSubstring("changed after it was signed"));

    const QString unsignedFile = folder.filePath(QStringLiteral("unsigned.exe"));
    REQUIRE(QFile::copy(QString::fromUtf8(OCAM_UNSIGNED_PROGRAM), unsignedFile));
    CHECK_THAT(problem(unsignedFile, microsoft), ContainsSubstring("not signed"));
    CHECK(problem(folder.filePath(QStringLiteral("missing.exe")), microsoft) != "");
}
#endif
