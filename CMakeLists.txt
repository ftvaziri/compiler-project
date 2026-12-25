
cmake_minimum_required(VERSION 3.16)
project(bminor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)


add_library(bminor_core
    src/lexer.cpp
    src/ast.cpp
    src/parser.cpp
    src/highlighter.cpp
    src/resolver.cpp
    src/type.cpp
    src/type_checker.cpp
    src/diagnostic_engine.cpp
    src/analysis.cpp 
    src/hover.cpp 
    src/completion.cpp
)

target_include_directories(bminor_core PUBLIC src)

add_executable(bminor src/main.cpp)
target_link_libraries(bminor PRIVATE bminor_core)

if(MSVC)
    target_compile_options(bminor PRIVATE /W4)
    target_compile_options(bminor_core PRIVATE /W4)
else()
    target_compile_options(bminor PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(bminor_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

enable_testing()

add_executable(bminor_tests tests/tests.cpp)
target_include_directories(bminor_tests PRIVATE src)
target_link_libraries(bminor_tests PRIVATE bminor_core)
add_test(NAME bminor_tests COMMAND bminor_tests)

# Sample tests
add_test(
    NAME valid_sample
    COMMAND bminor --check samples/valid.bminor
)

add_test(
    NAME invalid_sample
    COMMAND bminor --check samples/invalid.bminor
)

set_tests_properties(
    valid_sample invalid_sample
    PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)

set_tests_properties(invalid_sample PROPERTIES WILL_FAIL TRUE)

# Resolver tests
add_executable(resolver_tests tests/resolver_tests.cpp)
target_link_libraries(resolver_tests PRIVATE bminor_core)
add_test(NAME resolver_tests COMMAND resolver_tests)

# Type checker tests
add_executable(type_tests tests/type_tests.cpp)
target_link_libraries(type_tests PRIVATE bminor_core)
add_test(NAME type_tests COMMAND type_tests)

# Diagnostic tests
add_executable(diagnostic_tests tests/diagnostic_tests.cpp)
target_link_libraries(diagnostic_tests PRIVATE bminor_core)
add_test(NAME diagnostic_tests COMMAND diagnostic_tests)

# Hover tests
add_executable(hover_tests tests/hover_tests.cpp)
target_link_libraries(hover_tests PRIVATE bminor_core)
add_test(NAME hover_tests COMMAND hover_tests)

# Function argument completion tests
add_executable(argument_tests tests/argument_tests.cpp)
target_link_libraries(argument_tests PRIVATE bminor_core)
add_test(NAME argument_tests COMMAND argument_tests)