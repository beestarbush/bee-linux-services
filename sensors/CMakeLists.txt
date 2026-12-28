cmake_minimum_required(VERSION 3.20)
project(bee_sensors_service LANGUAGES CXX)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDBUSCPP REQUIRED IMPORTED_TARGET sdbus-c++)

add_executable(bee-sensors src/main.cpp src/Service.cpp)
target_compile_features(bee-sensors PRIVATE cxx_std_20)
target_include_directories(bee-sensors PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../common")
target_link_libraries(bee-sensors PRIVATE PkgConfig::SDBUSCPP)
target_compile_options(bee-sensors PRIVATE -Wall -Wextra -Wpedantic -Werror)

include(GNUInstallDirs)
install(TARGETS bee-sensors RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

option(BEE_BUILD_TESTS "Build service integration tests" ON)
if(BEE_BUILD_TESTS)
    add_executable(bee-sensors-tests tests/SensorsServiceTests.cpp)
    target_compile_features(bee-sensors-tests PRIVATE cxx_std_20)
    target_link_libraries(bee-sensors-tests PRIVATE PkgConfig::SDBUSCPP)
    target_compile_options(bee-sensors-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)

    enable_testing()
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    add_test(
        NAME sensors-service-private-bus
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh"
            "${DBUS_RUN_SESSION}"
            "$<TARGET_FILE:bee-sensors>"
            "$<TARGET_FILE:bee-sensors-tests>"
    )
    set_tests_properties(sensors-service-private-bus PROPERTIES TIMEOUT 20)
endif()
