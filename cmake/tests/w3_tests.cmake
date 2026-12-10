comm_add_test(test_fs tests/test_fs.cpp)
target_include_directories(test_fs PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
comm_add_test(test_env tests/test_env.cpp)
