// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// oxcam-i18n-strings <file>: writes the libraries' texts for lupdate (i18n/LibraryStrings.cpp,
// docs/translations.md). A developer tool, built with the tests and never installed.

#include "Translations.hpp"

#include <QCoreApplication>
#include <QStringList>
#include <cstdio>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() != 2) {
        std::fprintf(stderr, "usage: oxcam-i18n-strings <file>\n");
        return 2;
    }
    return ocam::gui::writeLibraryStrings(args[1]) ? 0 : 4;
}
