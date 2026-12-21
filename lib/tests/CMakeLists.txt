add_executable(hop_lib_tests
    log/log_test.cpp
    security/wipe_test.cpp
)
target_link_libraries(hop_lib_tests PRIVATE hop hop_log GTest::gtest_main)

gtest_discover_tests(hop_lib_tests PROPERTIES LABELS lib)
