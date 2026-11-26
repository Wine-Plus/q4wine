cmake_minimum_required(VERSION 3.24)

# q4wine-ctl: scriptable front-end to q4wine-backend (runners, components,
# dependencies, snapshots, recipes, diagnostics).

add_executable(q4wine-ctl
    main.cpp
    ctl.cpp
    cmd_runner.cpp
    cmd_prefix.cpp
    cmd_prefix_tools.cpp
    cmd_recipe.cpp
)

set_target_properties(q4wine-ctl PROPERTIES AUTOMOC OFF CXX_STANDARD 17)
target_link_libraries(q4wine-ctl PRIVATE q4wine-backend Qt6::Core)

IF( RELEASE )
    INSTALL(TARGETS q4wine-ctl RUNTIME DESTINATION ${APPS_ENTRY_PATH})
ENDIF( RELEASE )
