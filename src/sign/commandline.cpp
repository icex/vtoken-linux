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

  --name NAME   name to show for FILE, and to name the signed copy after
  --take        delete FILE once it has been read
  --refetched   say on the page that a web site has sent FILE again, so that it
                may differ from what the user has seen there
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
    enum Option { Name = 1, Take, Refetched, PrintUrl, Help, Version };
    static const option options[] = {
        {"name", required_argument, nullptr, Name},     {"take", no_argument, nullptr, Take},
        {"refetched", no_argument, nullptr, Refetched}, {"print-url", no_argument, nullptr, PrintUrl},
        {"help", no_argument, nullptr, Help},           {"version", no_argument, nullptr, Version},
        {nullptr, 0, nullptr, 0},
    };

    CommandLine result;
    for (int found; (found = getopt_long(argc, argv, "", options, nullptr)) != -1;) {
        switch (found) {
        case Name:
            result.name = QFile::decodeName(optarg);
            break;
        case Take:
            result.take = true;
            break;
        case Refetched:
            result.refetched = true;
            break;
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
    else if (result.take || result.refetched || !result.name.isEmpty())
        refuse("--take, --refetched and --name need a FILE");
    return result;
}

} // namespace vtoken::sign
