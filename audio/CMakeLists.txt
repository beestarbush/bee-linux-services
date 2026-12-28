cmake_minimum_required(VERSION 3.20)
project(bee_audio_service LANGUAGES CXX)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDBUSCPP REQUIRED IMPORTED_TARGET sdbus-c++)
pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET gstreamer-1.0)

add_executable(bee-audio
    src/main.cpp
    src/Config.cpp
    src/PreloadCache.cpp
    src/GstreamerPipeline.cpp
    src/Service.cpp
)
target_compile_features(bee-audio PRIVATE cxx_std_20)
target_include_directories(bee-audio PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../common")
target_link_libraries(bee-audio PRIVATE PkgConfig::SDBUSCPP PkgConfig::GSTREAMER)
target_compile_options(bee-audio PRIVATE -Wall -Wextra -Wpedantic -Werror)

include(GNUInstallDirs)
install(TARGETS bee-audio RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

option(BEE_BUILD_TESTS "Build service integration tests" ON)
if(BEE_BUILD_TESTS)
    add_executable(bee-audio-tests tests/AudioServiceTests.cpp)
    target_compile_features(bee-audio-tests PRIVATE cxx_std_20)
    target_link_libraries(bee-audio-tests PRIVATE PkgConfig::SDBUSCPP)
    target_compile_options(bee-audio-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)

    enable_testing()
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    add_test(
        NAME audio-service-private-bus
        COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh"
            "${DBUS_RUN_SESSION}"
            "$<TARGET_FILE:bee-audio>"
            "$<TARGET_FILE:bee-audio-tests>"
    )
endif()
