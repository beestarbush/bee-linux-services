cmake_minimum_required(VERSION 3.20)
project(bee_backlight_service LANGUAGES CXX)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDBUSCPP REQUIRED IMPORTED_TARGET sdbus-c++)

add_executable(bee-backlight src/main.cpp src/Service.cpp)
target_compile_features(bee-backlight PRIVATE cxx_std_20)
target_include_directories(bee-backlight PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../common")
target_link_libraries(bee-backlight PRIVATE PkgConfig::SDBUSCPP)
target_compile_options(bee-backlight PRIVATE -Wall -Wextra -Wpedantic -Werror)

include(GNUInstallDirs)
install(TARGETS bee-backlight RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

option(BEE_BUILD_TESTS "Build service integration tests" ON)
if(BEE_BUILD_TESTS)
    add_executable(bee-backlight-tests tests/BacklightServiceTests.cpp)
    target_compile_features(bee-backlight-tests PRIVATE cxx_std_20)
    target_link_libraries(bee-backlight-tests PRIVATE PkgConfig::SDBUSCPP)
    target_compile_options(bee-backlight-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)

    enable_testing()
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    add_test(
        NAME backlight-service-private-bus
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh"
            "${DBUS_RUN_SESSION}"
            "$<TARGET_FILE:bee-backlight>"
            "$<TARGET_FILE:bee-backlight-tests>"
    )
    set_tests_properties(backlight-service-private-bus PROPERTIES TIMEOUT 20)
endif()
