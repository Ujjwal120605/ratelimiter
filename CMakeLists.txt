cmake_minimum_required(VERSION 3.20)

project(ratelimiter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(RATELIMITER_BUILD_TESTS "Build GoogleTest targets" ON)

include(FetchContent)
find_package(Threads REQUIRED)

# nlohmann/json for config parsing.
FetchContent_Declare(
  nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
)
FetchContent_MakeAvailable(nlohmann_json)

# Crow for HTTP scaffolding (used later; included now for project setup completeness).
FetchContent_Declare(
  crow
  GIT_REPOSITORY https://github.com/CrowCpp/Crow.git
  GIT_TAG v1.2.0
)
FetchContent_MakeAvailable(crow)

find_package(PkgConfig REQUIRED)
pkg_check_modules(HIREDIS REQUIRED hiredis)

add_library(ratelimiter_infra
  src/redis_client.cpp
  src/config_loader.cpp
  src/token_bucket.cpp
  src/http_server.cpp
)

add_executable(ratelimiter_gateway src/main.cpp)
target_include_directories(ratelimiter_gateway PRIVATE include)
target_link_libraries(ratelimiter_gateway PRIVATE ratelimiter_infra)
set_target_properties(ratelimiter_gateway PROPERTIES
  CXX_STANDARD 17
  CXX_STANDARD_REQUIRED ON
)

target_include_directories(ratelimiter_infra
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${HIREDIS_INCLUDE_DIRS}
)

target_link_libraries(ratelimiter_infra
  PUBLIC
    Crow::Crow
    nlohmann_json::nlohmann_json
    Threads::Threads
    ${HIREDIS_LIBRARIES}
)

target_compile_options(ratelimiter_infra
  PRIVATE
    ${HIREDIS_CFLAGS_OTHER}
)

if(RATELIMITER_BUILD_TESTS)
  include(CTest)
  enable_testing()

  FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
  )
  FetchContent_MakeAvailable(googletest)

  add_executable(ratelimiter_infra_tests
    tests/test_infra_stub.cpp
    tests/test_token_bucket.cpp
  )

  target_link_libraries(ratelimiter_infra_tests
    PRIVATE
      GTest::gtest_main
      ratelimiter_infra
  )

  include(GoogleTest)
  gtest_discover_tests(ratelimiter_infra_tests)
endif()
