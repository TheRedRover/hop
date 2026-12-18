add_executable(hop_daemon_tests startup_test.cpp device_id_reader_test.cpp)
target_include_directories(hop_daemon_tests PRIVATE ../src)
target_compile_features(hop_daemon_tests PRIVATE cxx_std_20)
target_link_libraries(hop_daemon_tests PRIVATE hop GTest::gtest_main GTest::gmock)
target_compile_definitions(hop_daemon_tests PRIVATE HOPD_PATH="$<TARGET_FILE:hopd>")
add_dependencies(hop_daemon_tests hopd)

gtest_discover_tests(hop_daemon_tests PROPERTIES LABELS daemon)
