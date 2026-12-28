cmake_minimum_required(VERSION 3.20)
project(bee_health_service LANGUAGES CXX)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDBUSCPP REQUIRED IMPORTED_TARGET sdbus-c++)

add_executable(bee-health src/main.cpp src/Service.cpp)
target_compile_features(bee-health PRIVATE cxx_std_20)
target_include_directories(bee-health PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../common")
target_link_libraries(bee-health PRIVATE PkgConfig::SDBUSCPP)
target_compile_options(bee-health PRIVATE -Wall -Wextra -Wpedantic -Werror)

include(GNUInstallDirs)
install(TARGETS bee-health RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

option(BEE_BUILD_TESTS "Build service integration tests" ON)
if(BEE_BUILD_TESTS)
    add_executable(bee-health-tests tests/HealthServiceTests.cpp)
    target_compile_features(bee-health-tests PRIVATE cxx_std_20)
    target_link_libraries(bee-health-tests PRIVATE PkgConfig::SDBUSCPP)
    target_compile_options(bee-health-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)

    enable_testing()
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    add_test(
        NAME health-service-private-bus
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh"
            "${DBUS_RUN_SESSION}"
            "$<TARGET_FILE:bee-health>"
            "$<TARGET_FILE:bee-health-tests>"
    )
    set_tests_properties(health-service-private-bus PROPERTIES TIMEOUT 25)
endif()
