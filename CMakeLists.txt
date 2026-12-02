cmake_minimum_required(VERSION 3.16)
project(iso8583_day02_gateway LANGUAGES CXX)

add_executable(gateway
    src/main.cpp
    src/gateway.cpp
    src/session.cpp
    src/logger.cpp
)
target_compile_features(gateway PRIVATE cxx_std_17)
target_compile_options(gateway PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
target_include_directories(gateway PRIVATE include)
find_package(Threads REQUIRED)
find_package(Boost REQUIRED)
target_link_libraries(gateway PRIVATE Threads::Threads Boost::boost)

enable_testing()

add_executable(parser_tests
    tests/parser_tests.cpp
    src/iso8583_parser.cpp
)

target_include_directories(parser_tests PRIVATE include)
target_compile_features(parser_tests PRIVATE cxx_std_17)

add_test(NAME parser_tests COMMAND parser_tests)