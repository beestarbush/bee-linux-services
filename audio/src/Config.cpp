#include "Config.h"

#include <stdexcept>

namespace bee::audio
{

Config parseConfig(int argc, char** argv)
{
    Config arguments;
    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (i + 1 >= argc) {
            throw std::runtime_error("missing value for " + option);
        }
        if (option == "--recording-file") {
            arguments.recordingFile = argv[++i];
        }
        else if (option == "--sink") {
            arguments.sink = argv[++i];
            if (arguments.sink != "fakesink" && arguments.sink != "alsasink") {
                throw std::runtime_error("--sink must be fakesink or alsasink");
            }
        }
        else if (option == "--bus") {
            arguments.bus = argv[++i];
            if (arguments.bus != "system" && arguments.bus != "session") {
                throw std::runtime_error("--bus must be system or session");
            }
        }
        else {
            throw std::runtime_error("unknown option: " + option);
        }
    }
    if (arguments.recordingFile.empty() == arguments.sink.empty()) {
        throw std::runtime_error(
            "usage: bee-audio (--recording-file PATH | --sink fakesink|alsasink) [--bus system|session]");
    }
    return arguments;
}

} // namespace bee::audio
