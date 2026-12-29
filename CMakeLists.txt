cmake_minimum_required(VERSION 3.31)
project(vk-renderer VERSION 0.4.0 LANGUAGES C CXX)
include(CTest)

# Toolchain policy mirrors vkwrap: clang++ (MSVC ABI target) or MinGW g++,
# C++23.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    message(WARNING "Expected clang++/g++, got ${CMAKE_CXX_COMPILER_ID} (${CMAKE_CXX_COMPILER})")
endif()

# Submodules/toolchain (vkwrap, SDL3, ImGui, EnTT, ..., KTX), helper functions
# and the pinned scene downloads live in their own modules.
include(cmake/ThirdParty.cmake)
include(cmake/SceneAssets.cmake)
include(cmake/VkrHelpers.cmake)

# Keep the engine/editor static libraries at the build root (matching the old
# single-CMakeLists layout); tests and sample_game keep their subdirectory
# output paths.
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# Engine modules (core -> platform/asset -> gpu -> render -> world -> runtime).
add_subdirectory(engine)
add_subdirectory(editor)
add_subdirectory(apps/viewer)
add_subdirectory(games/sample)
add_subdirectory(tools/scene_schema)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
