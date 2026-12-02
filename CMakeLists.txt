cmake_minimum_required(VERSION 3.28)
project(snow_and_ice LANGUAGES CXX)

include(FetchContent)
set(BUILD_SHARED_LIBS OFF)
set(SFML_BUILD_GRAPHICS OFF)
set(SFML_BUILD_AUDIO OFF)
set(SFML_BUILD_NETWORK OFF)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

FetchContent_Declare(SFML
    URL https://codeload.github.com/SFML/SFML/tar.gz/refs/tags/3.0.2
    URL_HASH SHA256=0034e05f95509e5d3fb81b1625713e06da7b068f210288ce3fd67106f8f46995
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(SFML)

find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)

add_executable(snow_and_ice MACOSX_BUNDLE main.cpp)
target_compile_features(snow_and_ice PRIVATE cxx_std_17)
target_link_libraries(snow_and_ice PRIVATE SFML::Window OpenGL::GL Threads::Threads)
if(WIN32)
    target_compile_definitions(snow_and_ice PRIVATE NOMINMAX)
endif()

install(TARGETS snow_and_ice
    RUNTIME DESTINATION .
    BUNDLE DESTINATION .
)
install(FILES "${sfml_SOURCE_DIR}/license.md" DESTINATION . RENAME SFML-LICENSE.md)
