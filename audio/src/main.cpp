#include "Config.h"
#include "Service.h"

#include <sdbus-c++/sdbus-c++.h>

#include <iostream>

int main(int argc, char** argv)
{
    try {
        const auto config = bee::audio::parseConfig(argc, argv);
        auto connection = config.bus == "session"
                              ? sdbus::createSessionBusConnection()
                              : sdbus::createSystemBusConnection();
        auto object = sdbus::createObject(*connection, sdbus::ObjectPath{"/org/bee/Audio"});

        bee::audio::Service service(config);
        service.registerInterfaces(*object);
        connection->requestName(sdbus::ServiceName{"org.bee.Audio"});
        service.run(*connection, *object);
    } catch (const std::exception& error) {
        std::cerr << "bee-audio: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
