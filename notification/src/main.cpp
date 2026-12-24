#include "Service.h"

#include <sdbus-c++/sdbus-c++.h>

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

int main(int argc, char** argv)
{
    try {
        bee::notification::Config config;
        for (int i = 1; i < argc; ++i) {
            const std::string option = argv[i];
            if (i + 1 >= argc)
                throw std::runtime_error("missing value for " + option);
            if (option == "--data-dir")
                config.dataDirectory = argv[++i];
            else if (option == "--bus")
                config.bus = argv[++i];
            else if (option == "--max-items")
                config.maxItems = std::stoull(argv[++i]);
            else if (option == "--source-acl") {
                const std::string spec = argv[++i];
                const auto colon = spec.find(':');
                if (colon == std::string::npos)
                    throw std::runtime_error("--source-acl expects source:uid1,uid2");
                std::stringstream ss(spec.substr(colon + 1));
                std::string token;
                std::set<std::uint32_t> uids;
                while (std::getline(ss, token, ',')) {
                    if (!token.empty())
                        uids.insert(static_cast<std::uint32_t>(std::stoul(token)));
                }
                config.sourceAcls[spec.substr(0, colon)] = std::move(uids);
            }
            else
                throw std::runtime_error("unknown option: " + option);
        }
        if (config.dataDirectory.empty() || (config.bus != "system" && config.bus != "session")) {
            throw std::runtime_error("usage: bee-notification --data-dir PATH [--bus system|session] [--source-acl SRC:UIDS]");
        }

        auto connection = config.bus == "session" ? sdbus::createSessionBusConnection()
                                                  : sdbus::createSystemBusConnection();
        auto object = sdbus::createObject(*connection, sdbus::ObjectPath{"/org/bee/Notification"});
        bee::notification::Service service(*connection, config);
        service.registerInterfaces(*object);
        connection->requestName(sdbus::ServiceName{"org.bee.Notification"});
        connection->enterEventLoop();
    } catch (const std::exception& error) {
        std::cerr << "bee-notification: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
