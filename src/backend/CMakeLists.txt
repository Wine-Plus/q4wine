cmake_minimum_required(VERSION 3.24)

# q4wine-backend: GUI-free backend for runners, dependencies, DLL components,
# snapshots, recipes and diagnostics. See docs/MODERNIZATION.md.

find_package(Qt6 REQUIRED COMPONENTS Core Network Sql)
find_package(LibArchive 3.3 REQUIRED)
find_package(yaml-cpp REQUIRED)

add_library(q4wine-backend STATIC
    archive.cpp
    componentrepository.cpp
    database.cpp
    dependencies.cpp
    diagnostics.cpp
    dllcomponents.cpp
    downloader.cpp
    paths.cpp
    recipes.cpp
    runner.cpp
    snapshots.cpp
    winetool.cpp
)

set_target_properties(q4wine-backend PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    AUTOMOC OFF
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)

target_compile_definitions(q4wine-backend PRIVATE
    Q4WINE_BACKEND_VERSION="${APP_VERSION}")

target_include_directories(q4wine-backend PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..)

target_link_libraries(q4wine-backend
    PUBLIC Qt6::Core Qt6::Network Qt6::Sql
    PRIVATE LibArchive::LibArchive yaml-cpp::yaml-cpp)

# Bundled installation recipes.
target_compile_definitions(q4wine-backend PRIVATE
    Q4WINE_DATA_RECIPES_DIR="${THEMES_ENTRY_PATH}/recipes")
if (NOT RELEASE)
    target_compile_definitions(q4wine-backend PRIVATE
        Q4WINE_SOURCE_RECIPES_DIR="${CMAKE_SOURCE_DIR}/recipes")
endif ()
if (RELEASE)
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/recipes/
            DESTINATION ${THEMES_ENTRY_PATH}/recipes
            FILES_MATCHING PATTERN "*.yml")
endif ()
