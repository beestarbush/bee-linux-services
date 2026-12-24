#include "Service.h"

#include <sdbus-c++/sdbus-c++.h>

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc, char** argv)
{
    try {
        std::filesystem::path sysfsDirectory;
        std::string bus = "system";
        for (int i = 1; i < argc; ++i) {
            const std::string option = argv[i];
            if (i + 1 >= argc)
                throw std::runtime_error("missing value for " + option);
            if (option == "--sysfs-dir")
                sysfsDirectory = argv[++i];
            else if (option == "--bus")
                bus = argv[++i];
            else
                throw std::runtime_error("unknown option: " + option);
        }
        if (sysfsDirectory.empty() || (bus != "system" && bus != "session")) {
            throw std::runtime_error("usage: bee-backlight --sysfs-dir PATH [--bus system|session]");
        }

        bee::backlight::Service service(sysfsDirectory);
        auto connection = bus == "session" ? sdbus::createSessionBusConnection()
                                           : sdbus::createSystemBusConnection();
        auto object = sdbus::createObject(*connection, sdbus::ObjectPath{"/org/bee/Backlight"});
        service.registerInterfaces(*object);
        connection->requestName(sdbus::ServiceName{"org.bee.Backlight"});
        connection->enterEventLoop();
    } catch (const std::exception& error) {
        std::cerr << "bee-backlight: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
