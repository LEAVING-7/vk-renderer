cmake_minimum_required(VERSION 3.31)
project(vk-renderer VERSION 0.1.0 LANGUAGES C CXX)

# Toolchain policy mirrors vkwrap: clang++ (MSVC ABI target), C++23.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(WARNING "Expected clang++, got ${CMAKE_CXX_COMPILER_ID} (${CMAKE_CXX_COMPILER})")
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

# SDL3 provides the window system and the main-callback entry point. Use the
# upstream subsystem switches: only the static library with video + Vulkan
# (plus its required events/timer basics) is enabled; audio, GPU, render and
# the other optional subsystems are disabled.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL/CMakeLists.txt")
    message(FATAL_ERROR
        "SDL3 submodule is not initialized. Run:\n"
        "  git submodule update --init --recursive")
endif()
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_UNINSTALL OFF CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_JOYSTICK OFF CACHE BOOL "" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
set(SDL_HIDAPI OFF CACHE BOOL "" FORCE)
set(SDL_POWER OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
set(SDL_TRAY OFF CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_DUMMYVIDEO OFF CACHE BOOL "" FORCE)
set(SDL_OFFSCREEN OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/SDL)

# Reuse vkwrap's GLSL -> embedded SPIR-V helper and warning/toolchain options.
find_program(VKWRAP_GLSLANG_VALIDATOR glslangValidator
    HINTS "$ENV{VULKAN_SDK}/Bin"
    REQUIRED)
include("${CMAKE_CURRENT_SOURCE_DIR}/third_party/vkwrap/cmake/ShaderCompiler.cmake")

add_executable(vk_renderer
    src/Main.cpp
    src/Screenshot.cpp
    src/SdlMain.cpp)
target_include_directories(vk_renderer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(vk_renderer PRIVATE vkw::vkwrap SDL3::SDL3)
vkwrap_apply_options(vk_renderer)
vkwrap_embed_spirv(vk_renderer "${CMAKE_CURRENT_BINARY_DIR}/generated"
    shaders/triangle.vert
    shaders/triangle.frag)
