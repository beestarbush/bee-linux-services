#include "Config.h"
#include "Service.h"

#include <sdbus-c++/sdbus-c++.h>

#include <iostream>

int main(int argc, char** argv)
{
    try {
        const auto config = bee::store::parseConfig(argc, argv);
        auto connection = config.bus == "session"
                              ? sdbus::createSessionBusConnection()
                              : sdbus::createSystemBusConnection();
        auto object = sdbus::createObject(*connection, sdbus::ObjectPath{"/org/bee/Store"});

        bee::store::Service service(*connection, config);
        service.registerInterfaces(*object);
        connection->requestName(sdbus::ServiceName{"org.bee.Store"});
        connection->enterEventLoop();
    } catch (const std::exception& error) {
        std::cerr << "bee-store: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
