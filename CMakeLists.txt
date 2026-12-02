cmake_minimum_required(VERSION 3.25)

project(cpp_orderbook
    VERSION 1.0.0
    DESCRIPTION "Limit order book a párovací engine v C++20"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Typ sestavení" FORCE)
endif()

option(OB_BUILD_TESTS "Sestavit testy (GoogleTest)" ON)
option(OB_BUILD_BENCH "Sestavit benchmark" ON)
option(OB_SANITIZE "Zapnout AddressSanitizer a UndefinedBehaviorSanitizer" OFF)
option(OB_WERROR "Varování jako chyby" OFF)

if(OB_SANITIZE)
    if(MSVC)
        message(FATAL_ERROR "OB_SANITIZE je podporované jen pro GCC a Clang")
    endif()
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# Přísná varování jen pro vlastní cíle (ne pro staženou GoogleTest).
add_library(ob_warnings INTERFACE)
if(MSVC)
    target_compile_options(ob_warnings INTERFACE /W4 /permissive- $<$<BOOL:${OB_WERROR}>:/WX>)
else()
    target_compile_options(ob_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wnon-virtual-dtor -Wold-style-cast
        $<$<BOOL:${OB_WERROR}>:-Werror>)
endif()

add_library(orderbook
    src/order_book.cpp
    src/csv.cpp)
target_include_directories(orderbook PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(orderbook PUBLIC cxx_std_20)
target_link_libraries(orderbook PRIVATE ob_warnings)

add_executable(ob_replay tools/replay_main.cpp)
target_link_libraries(ob_replay PRIVATE orderbook ob_warnings)

if(OB_BUILD_BENCH)
    add_executable(ob_bench bench/bench_main.cpp)
    target_link_libraries(ob_bench PRIVATE orderbook ob_warnings)
endif()

if(OB_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
