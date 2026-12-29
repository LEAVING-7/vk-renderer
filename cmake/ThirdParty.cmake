# Third-party dependencies and toolchain setup, included by the top-level
# CMakeLists.txt. Order matters: vkwrap and SDL must exist before the targets
# that link them are defined.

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

# --- Third-party: zlib (static, feeds libspng), libspng, cgltf, ImGui, EnTT,
# Glaze -- pinned git submodules under third_party/ (see .gitmodules).
foreach(dep cgltf glm libspng imgui zlib entt glaze doctest)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/${dep}")
        message(FATAL_ERROR
            "third_party/${dep} submodule is not initialized. Run:\n"
            "  git submodule update --init --recursive")
    endif()
endforeach()

# EnTT is header-only (ECS world).
add_library(entt INTERFACE)
target_include_directories(entt SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/entt/src")
target_compile_features(entt INTERFACE cxx_std_17)

# Glaze is header-only C++23 reflection-based serialization/deserialization
# (used for the JSON .vkrscene format).
add_library(glaze INTERFACE)
add_library(glaze::glaze ALIAS glaze)
target_include_directories(glaze SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/glaze/include")
target_compile_features(glaze INTERFACE cxx_std_23)

# doctest is header-only (unit test framework for vkr_tests).
add_library(doctest INTERFACE)
add_library(doctest::doctest ALIAS doctest)
target_include_directories(doctest SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/doctest")

set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/zlib)

# libspng's own CMakeLists requires a system ZLIB via find_package; build its
# single translation unit directly and link the static zlibstatic target.
add_library(spng STATIC third_party/libspng/spng/spng.c)
target_include_directories(spng PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libspng/spng")
target_compile_definitions(spng PUBLIC SPNG_STATIC)
target_link_libraries(spng PRIVATE ZLIB::ZLIBSTATIC)

# cgltf is header-only; the implementation is compiled into GltfLoader.cpp.
add_library(cgltf INTERFACE)
target_include_directories(cgltf INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cgltf")

# GLM is header-only and provides the linear algebra for scene/camera math.
add_library(glm INTERFACE)
target_include_directories(glm INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/glm")

# Dear ImGui with the SDL3 + Vulkan backends. The Vulkan backend is compiled
# against volk (IMGUI_IMPL_VULKAN_USE_VOLK): calling the loader prototypes
# directly would let volk's same-named function-pointer variables (from
# vkwrap_volk) satisfy the symbols first, jumping into data. Renderer loads
# the volk globals (volkLoadInstance/volkLoadDevice) before backend init.
add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_demo.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/backends/imgui_impl_sdl3.cpp
    third_party/imgui/backends/imgui_impl_vulkan.cpp)
target_include_directories(imgui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/backends")
target_compile_definitions(imgui PRIVATE IMGUI_IMPL_VULKAN_USE_VOLK)
target_link_libraries(imgui PUBLIC SDL3::SDL3 PRIVATE vkwrap_volk)

# --- KTX: local installation, deliberately not a submodule -------------------
# The KTX-Software CMake package (KTX::ktx, shared library) is located on the
# developer machine instead of being vendored: set KTX_DIR or the KTX_SDK
# environment variable to point at another installation.
find_package(KTX QUIET HINTS "$ENV{KTX_SDK}" "D:/MyPrograms/KTX-Software")
if(NOT KTX_FOUND)
    message(FATAL_ERROR
        "KTX CMake package not found. Install KTX-Software locally and point "
        "KTX_DIR (or the KTX_SDK environment variable) at its lib/cmake/ktx "
        "directory, e.g. -DKTX_DIR=D:/MyPrograms/KTX-Software/lib/cmake/ktx")
endif()
