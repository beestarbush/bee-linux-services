#include "Service.h"

#include <sdbus-c++/sdbus-c++.h>

#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc, char** argv)
{
    try {
        bee::health::Config config;
        for (int i = 1; i < argc; ++i) {
            const std::string option = argv[i];
            if (i + 1 >= argc)
                throw std::runtime_error("missing value for " + option);
            if (option == "--bus")
                config.bus = argv[++i];
            else if (option == "--thermal-file")
                config.thermalFile = argv[++i];
            else if (option == "--peer") {
                const std::string spec = argv[++i];
                const auto p1 = spec.find(':');
                const auto p2 = p1 == std::string::npos ? std::string::npos : spec.find(':', p1 + 1);
                const auto p3 = p2 == std::string::npos ? std::string::npos : spec.find(':', p2 + 1);
                if (p1 == std::string::npos || p2 == std::string::npos || p3 == std::string::npos) {
                    throw std::runtime_error("--peer expects id:bus_name:object_path:required|optional");
                }
                bee::health::PeerConfig peer{
                    spec.substr(0, p1),
                    spec.substr(p1 + 1, p2 - p1 - 1),
                    spec.substr(p2 + 1, p3 - p2 - 1),
                    spec.substr(p3 + 1) == "required"};
                if (peer.busName == "org.bee.Health")
                    throw std::runtime_error("health cannot peer itself");
                config.peers.push_back(std::move(peer));
            }
            else
                throw std::runtime_error("unknown option: " + option);
        }
        if (config.bus != "system" && config.bus != "session") {
            throw std::runtime_error("--bus must be system or session");
        }

        auto connection = config.bus == "session" ? sdbus::createSessionBusConnection()
                                                  : sdbus::createSystemBusConnection();
        auto object = sdbus::createObject(*connection, sdbus::ObjectPath{"/org/bee/Health"});
        bee::health::Service service(*connection, config);
        service.registerInterfaces(*object);
        connection->requestName(sdbus::ServiceName{"org.bee.Health"});
        connection->enterEventLoop();
    } catch (const std::exception& error) {
        std::cerr << "bee-health: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
