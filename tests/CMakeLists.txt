cmake_minimum_required(VERSION 3.24)

find_package(Qt6 REQUIRED COMPONENTS Test)

set(Q4WINE_TESTS
    test_archive
    test_database
    test_dependencies
    test_diagnostics
    test_dllcomponents
    test_downloader
    test_prefixtransfer
    test_recipes
    test_registry
    test_repository
    test_runner
    test_snapshots
    test_winetool
)

foreach(t ${Q4WINE_TESTS})
    add_executable(${t} ${t}.cpp testutil.h)
    set_target_properties(${t} PROPERTIES AUTOMOC ON CXX_STANDARD 17)
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${t} PRIVATE q4wine-backend Qt6::Test)
    add_test(NAME ${t} COMMAND ${t})
    # Never touch the real user data or network-dependent defaults.
    set_tests_properties(${t} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()

# The per-prefix options are part of the old core, not of the backend library,
# so their test brings the one source file along.
add_executable(test_prefixoptions test_prefixoptions.cpp
    ${CMAKE_SOURCE_DIR}/src/core/prefixoptions.cpp)
set_target_properties(test_prefixoptions PROPERTIES AUTOMOC ON CXX_STANDARD 17)
target_include_directories(test_prefixoptions PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_prefixoptions PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_prefixoptions COMMAND test_prefixoptions)
set_tests_properties(test_prefixoptions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Talks to a real Wine build (skips without one); creates a temporary prefix.
set_tests_properties(test_winetool PROPERTIES TIMEOUT 900 LABELS integration)
target_compile_definitions(test_winetool PRIVATE Q4WINE_TEST_RECIPES="${CMAKE_SOURCE_DIR}/recipes")

# Widget tests for the new manager dialogs (offscreen platform).
foreach(t test_gui_runners test_gui_tools)
    add_executable(${t} ${t}.cpp testutil.h)
    set_target_properties(${t} PROPERTIES AUTOMOC ON CXX_STANDARD 17)
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${t} PRIVATE q4wine-manager-ui Qt6::Test Qt6::Widgets)
    add_test(NAME ${t} COMMAND ${t})
    set_tests_properties(${t} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" LABELS gui)
endforeach()
