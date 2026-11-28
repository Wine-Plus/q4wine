cmake_minimum_required(VERSION 3.24)

# Qt Widgets front-ends for q4wine-backend: runners, DLL components,
# dependencies, snapshots, recipes, diagnostics. Kept as a library so the
# dialogs can be exercised by tests without the full Q4Wine main window.

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_library(q4wine-manager-ui STATIC
    backgroundtask.cpp
    taskpanel.cpp
    runnersdialog.cpp
    winepluswidget.cpp
    prefixtransferdialogs.cpp
    prefixtoolsdialog.cpp
    recipesdialog.cpp
    systemreportdialog.cpp
)

set_target_properties(q4wine-manager-ui PROPERTIES
    AUTOMOC ON
    AUTOUIC OFF
    POSITION_INDEPENDENT_CODE ON
    CXX_STANDARD 17)

target_include_directories(q4wine-manager-ui PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(q4wine-manager-ui PUBLIC q4wine-backend Qt6::Widgets)
