cmake_minimum_required(VERSION 3.24)

project(Q4Wine)

option(BUILD_TESTING "Build the backend unit tests" ON)
if (BUILD_TESTING)
    enable_testing()
endif (BUILD_TESTING)

add_subdirectory(src)
