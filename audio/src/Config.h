#pragma once

#include <filesystem>
#include <string>

namespace bee::audio
{

struct Config
{
    std::filesystem::path recordingFile;
    std::string bus = "system";
    std::string sink;
};

Config parseConfig(int argc, char** argv);

} // namespace bee::audio
