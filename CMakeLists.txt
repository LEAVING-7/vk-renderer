cmake_minimum_required(VERSION 3.31)
project(vk-renderer VERSION 0.1.0 LANGUAGES C CXX)

# Toolchain policy mirrors vkwrap: clang++ (MSVC ABI target), C++23.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(WARNING "Expected clang++, got ${CMAKE_CXX_COMPILER_ID} (${CMAKE_CXX_COMPILER})")
endif()

if(NOT WIN32)
    message(FATAL_ERROR "vk-renderer currently targets Win32 only.")
endif()

# vkwrap is consumed from a submodule as a subproject (tests/examples stay off).
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/vkwrap/CMakeLists.txt")
    message(FATAL_ERROR
        "vkwrap submodule is not initialized. Run:\n"
        "  git submodule update --init --recursive")
endif()
set(VKWRAP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(VKWRAP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/vkwrap)

# Reuse vkwrap's GLSL -> embedded SPIR-V helper and warning/toolchain options.
find_program(VKWRAP_GLSLANG_VALIDATOR glslangValidator
    HINTS "$ENV{VULKAN_SDK}/Bin"
    REQUIRED)
include("${CMAKE_CURRENT_SOURCE_DIR}/third_party/vkwrap/cmake/ShaderCompiler.cmake")

add_executable(vk_renderer
    src/main.cpp
    src/Screenshot.cpp
    src/Win32Surface.cpp
    src/Win32Window.cpp)
target_include_directories(vk_renderer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(vk_renderer PRIVATE vkw::vkwrap user32 gdi32)
vkwrap_apply_options(vk_renderer)
vkwrap_embed_spirv(vk_renderer "${CMAKE_CURRENT_BINARY_DIR}/generated"
    shaders/triangle.vert
    shaders/triangle.frag)
