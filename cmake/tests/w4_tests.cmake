add_library(comm_test_plugin SHARED tests/comm_test_plugin.cpp)
comm_configure_target(comm_test_plugin ON)

add_executable(test_dylib tests/test_dylib.cpp)
target_link_libraries(test_dylib PRIVATE comm)
target_include_directories(test_dylib PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
comm_configure_target(test_dylib ON)
add_dependencies(test_dylib comm_test_plugin)
add_test(NAME test_dylib COMMAND test_dylib $<TARGET_FILE:comm_test_plugin>)

if(MINGW)
    target_link_options(test_dylib PRIVATE -municode)
endif()
