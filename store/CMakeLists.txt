cmake_minimum_required(VERSION 3.20)
project(bee_store_service LANGUAGES CXX)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDBUSCPP REQUIRED IMPORTED_TARGET sdbus-c++)
pkg_check_modules(SQLITE3 REQUIRED IMPORTED_TARGET sqlite3)

add_executable(bee-store
    src/main.cpp
    src/Config.cpp
    src/FileRepository.cpp
    src/DataRepository.cpp
    src/Service.cpp
)
target_compile_features(bee-store PRIVATE cxx_std_20)
target_include_directories(bee-store PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../common")
target_link_libraries(bee-store PRIVATE PkgConfig::SDBUSCPP PkgConfig::SQLITE3)
target_compile_options(bee-store PRIVATE -Wall -Wextra -Wpedantic -Werror)

include(GNUInstallDirs)
install(TARGETS bee-store RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

option(BEE_BUILD_TESTS "Build service integration tests" ON)
if(BEE_BUILD_TESTS)
    add_executable(bee-store-tests tests/StoreServiceTests.cpp)
    target_compile_features(bee-store-tests PRIVATE cxx_std_20)
    target_link_libraries(bee-store-tests PRIVATE PkgConfig::SDBUSCPP)
    target_compile_options(bee-store-tests PRIVATE -Wall -Wextra -Wpedantic -Werror)

    enable_testing()
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    add_test(
        NAME store-service-private-bus
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.sh"
            "${DBUS_RUN_SESSION}"
            "$<TARGET_FILE:bee-store>"
            "$<TARGET_FILE:bee-store-tests>"
    )
    set_tests_properties(store-service-private-bus PROPERTIES TIMEOUT 30)
endif()
