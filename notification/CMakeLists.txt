cmake_minimum_required(VERSION 3.20)
project(bee_notification_service LANGUAGES CXX)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDBUSCPP REQUIRED IMPORTED_TARGET sdbus-c++)
pkg_check_modules(SQLITE3 REQUIRED IMPORTED_TARGET sqlite3)

add_executable(bee-notification src/main.cpp src/NotificationRepository.cpp src/Service.cpp)
target_compile_features(bee-notification PRIVATE cxx_std_20)
target_include_directories(bee-notification PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../common")
target_link_libraries(bee-notification PRIVATE PkgConfig::SDBUSCPP PkgConfig::SQLITE3)
target_compile_options(bee-notification PRIVATE -Wall -Wextra -Wpedantic -Werror)

include(GNUInstallDirs)
install(TARGETS bee-notification RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

option(BEE_BUILD_TESTS "Build service integration tests" ON)
if(BEE_BUILD_TESTS)
    add_executable(bee-notification-tests tests/NotificationServiceTests.cpp)
    target_compile_features(bee-notification-tests PRIVATE cxx_std_20)
    target_link_libraries(bee-notification-tests PRIVATE PkgConfig::SDBUSCPP)
    target_compile_options(bee-notification-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)

    enable_testing()
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    add_test(
        NAME notification-service-private-bus
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh"
            "${DBUS_RUN_SESSION}"
            "$<TARGET_FILE:bee-notification>"
            "$<TARGET_FILE:bee-notification-tests>"
    )
    set_tests_properties(notification-service-private-bus PROPERTIES TIMEOUT 25)
endif()
