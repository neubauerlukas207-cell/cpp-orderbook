include(FetchContent)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
    URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(ob_tests
    test_matching.cpp
    test_modify_cancel.cpp
    test_csv.cpp
    test_property.cpp
    test_id_map.cpp)
target_link_libraries(ob_tests PRIVATE orderbook ob_warnings GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(ob_tests DISCOVERY_TIMEOUT 60)
