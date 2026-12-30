cmake_minimum_required(VERSION 3.14)
project(Yenv VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Fetch nlohmann_json single header
include(FetchContent)
FetchContent_Declare(
  json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp
  DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_MakeAvailable(json)
FetchContent_GetProperties(json SOURCE_DIR json_src_dir)

# Create an INTERFACE library for json
add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json INTERFACE ${json_src_dir})
file(MAKE_DIRECTORY ${json_src_dir}/nlohmann)
file(COPY ${json_src_dir}/json.hpp DESTINATION ${json_src_dir}/nlohmann)

# Setup Yenv executable
add_executable(yenv 
    src/main.cpp
    src/cli.cpp
    src/utils.cpp
)

target_include_directories(yenv PRIVATE include)
target_link_libraries(yenv PRIVATE 
    nlohmann_json
)

if(MSVC)
  # sources are UTF-8 (the ✓ marks); getenv and friends are fine here
  target_compile_options(yenv PRIVATE /utf-8 /W3)
  target_compile_definitions(yenv PRIVATE _CRT_SECURE_NO_WARNINGS)
  # UTF-8 for getenv, std::filesystem and argv: a user name such as "Kullanıcı" is part of every path here
  target_sources(yenv PRIVATE src/yenv.manifest)
else()
  target_compile_options(yenv PRIVATE -Wall -Wextra)
endif()

find_package(Threads REQUIRED)
target_link_libraries(yenv PRIVATE Threads::Threads)

include(GNUInstallDirs)
install(TARGETS yenv
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
