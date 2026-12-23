// SPDX-License-Identifier: GPL-3.0-or-later
#include "commandline.h"

#include "vtoken_config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <cstdio>
#include <cstdlib>
#include <getopt.h>

namespace vtoken::sign {

namespace {

constexpr char Usage[] = R"(Usage: vtoken-sign [OPTION]... [FILE]
Sign a PDF with a Paperless vToken certificate, in the browser.

  --print-url   print the address of the page instead of opening it, and go on
                in the background
  --help        show this text
  --version     show the version
)";

[[noreturn]] void refuse(const char *reason)
{
    std::fprintf(stderr, "vtoken-sign: %s\nTry \"vtoken-sign --help\".\n", reason);
    std::exit(2);
}

} // namespace

CommandLine parseCommandLine(int argc, char **argv)
{
    enum Option { PrintUrl = 1, Help, Version };
    static const option options[] = {
        {"print-url", no_argument, nullptr, PrintUrl},
        {"help", no_argument, nullptr, Help},
        {"version", no_argument, nullptr, Version},
        {nullptr, 0, nullptr, 0},
    };

    CommandLine result;
    for (int found; (found = getopt_long(argc, argv, "", options, nullptr)) != -1;) {
        switch (found) {
        case PrintUrl:
            result.printUrl = true;
            break;
        case Help:
            std::fputs(Usage, stdout);
            std::exit(0);
        case Version:
            std::puts("vtoken-sign " VTOKEN_VERSION);
            std::exit(0);
        default:
            // getopt_long has said what is wrong.
            std::exit(2);
        }
    }

    if (argc - optind > 1)
        refuse("one document at a time");
    if (optind < argc)
        result.file = QFileInfo(QFile::decodeName(argv[optind])).absoluteFilePath();
    return result;
}

} // namespace vtoken::sign
