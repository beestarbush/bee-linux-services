#include "Service.h"

#include <sdbus-c++/sdbus-c++.h>

#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc, char** argv)
{
    try {
        bee::sensors::Config config;
        for (int i = 1; i < argc; ++i) {
            const std::string option = argv[i];
            if (i + 1 >= argc)
                throw std::runtime_error("missing value for " + option);
            if (option == "--iio-dir")
                config.iioDirectory = argv[++i];
            else if (option == "--ambient-file")
                config.ambientFile = argv[++i];
            else if (option == "--max-age-s")
                config.maxAgeSeconds = std::stoull(argv[++i]);
            else if (option == "--bus")
                config.bus = argv[++i];
            else
                throw std::runtime_error("unknown option: " + option);
        }
        if ((config.iioDirectory.empty() && config.ambientFile.empty()) ||
            (config.bus != "system" && config.bus != "session")) {
            throw std::runtime_error(
                "usage: bee-sensors [--iio-dir PATH] [--ambient-file PATH] [--max-age-s N] [--bus system|session]");
        }

        bee::sensors::Service service(config);
        auto connection = config.bus == "session" ? sdbus::createSessionBusConnection()
                                                  : sdbus::createSystemBusConnection();
        auto object = sdbus::createObject(*connection, sdbus::ObjectPath{"/org/bee/Sensors"});
        service.registerInterfaces(*object);
        connection->requestName(sdbus::ServiceName{"org.bee.Sensors"});
        connection->enterEventLoop();
    } catch (const std::exception& error) {
        std::cerr << "bee-sensors: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
