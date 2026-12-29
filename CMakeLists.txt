cmake_minimum_required(VERSION 3.31)
project(vk-renderer VERSION 0.4.0 LANGUAGES C CXX)
include(CTest)

# Toolchain policy mirrors vkwrap: clang++ (MSVC ABI target) or MinGW g++,
# C++23.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    message(WARNING "Expected clang++/g++, got ${CMAKE_CXX_COMPILER_ID} (${CMAKE_CXX_COMPILER})")
endif()

# Submodules/toolchain (vkwrap, SDL3, ImGui, EnTT, ..., KTX) and the pinned
# scene downloads live in their own modules.
include(cmake/ThirdParty.cmake)
include(cmake/SceneAssets.cmake)

# Copies the KTX/zstd runtime DLLs next to an executable so it starts from its
# own directory without extra PATH setup.
function(vkr_copy_runtime_dlls target)
    if(TARGET KTX::ktx)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:KTX::ktx>" "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
    if(TARGET zstd::libzstd_shared)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:zstd::libzstd_shared>" "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
endfunction()

# --- core ---------------------------------------------------------------------
add_library(vkr_core STATIC engine/core/src/Log.cpp)
target_include_directories(vkr_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/core/include")
target_compile_features(vkr_core PUBLIC cxx_std_23)
target_link_libraries(vkr_core PUBLIC glm vkwrap_volk)
vkwrap_apply_options(vkr_core)

# --- platform -----------------------------------------------------------------
add_library(vkr_platform STATIC
    engine/platform/src/FileMapping.cpp
    engine/platform/src/Window.cpp)
target_include_directories(vkr_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/platform/include")
target_link_libraries(vkr_platform PUBLIC vkr_core SDL3::SDL3 vkwrap_volk)
vkwrap_apply_options(vkr_platform)

# --- asset --------------------------------------------------------------------
add_library(vkr_asset STATIC
    engine/asset/src/AssetRegistry.cpp
    engine/asset/src/EnvironmentBaker.cpp
    engine/asset/src/GltfLoader.cpp
    engine/asset/src/TextureLoader.cpp)
target_include_directories(vkr_asset PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/asset/include")
target_link_libraries(vkr_asset PUBLIC vkr_core vkr_platform glm
    PRIVATE cgltf spng KTX::ktx)
vkwrap_apply_options(vkr_asset)

# --- gpu ----------------------------------------------------------------------
add_library(vkr_gpu STATIC
    engine/gpu/src/BindlessResources.cpp
    engine/gpu/src/DeletionQueue.cpp
    engine/gpu/src/EnvironmentBaker.cpp
    engine/gpu/src/FrameLoop.cpp
    engine/gpu/src/GpuContext.cpp
    engine/gpu/src/GpuProfiler.cpp
    engine/gpu/src/MaterialTable.cpp
    engine/gpu/src/Screenshot.cpp)
target_include_directories(vkr_gpu PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/gpu/include")
target_link_libraries(vkr_gpu PUBLIC vkr_core vkr_platform vkr_asset vkw::vkwrap SDL3::SDL3)
vkwrap_apply_options(vkr_gpu)
vkwrap_embed_spirv(vkr_gpu "${CMAKE_CURRENT_BINARY_DIR}/generated/gpu"
    shaders/passes/bake_dfg.frag
    shaders/passes/bake_irradiance.frag
    shaders/passes/bake_prefilter.frag
    shaders/passes/fullscreen.vert)

# --- render (no SDL, no world, no editor) ------------------------------------
add_library(vkr_render STATIC
    engine/render/src/Capture.cpp
    engine/render/src/DrawList.cpp
    engine/render/src/FrameResources.cpp
    engine/render/src/PassLayouts.cpp
    engine/render/src/Renderer.cpp
    engine/render/src/RenderTargets.cpp
    engine/render/src/RenderWorld.cpp
    engine/render/src/ShadowCascades.cpp
    engine/render/src/passes/AoPass.cpp
    engine/render/src/passes/CullPass.cpp
    engine/render/src/passes/GBufferPass.cpp
    engine/render/src/passes/HiZPass.cpp
    engine/render/src/passes/LightingPass.cpp
    engine/render/src/passes/ShadowPass.cpp
    engine/render/src/passes/TonemapPass.cpp
    engine/render/src/passes/TransparentPass.cpp)
target_include_directories(vkr_render PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/render/include")
target_link_libraries(vkr_render PUBLIC vkr_core vkr_gpu vkr_asset glm)
target_include_directories(vkr_render PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/gpu")
vkwrap_apply_options(vkr_render)
vkwrap_embed_spirv(vkr_render "${CMAKE_CURRENT_BINARY_DIR}/generated/render"
    shaders/passes/ao.frag
    shaders/passes/cull_frustum.comp
    shaders/passes/cull_occlusion.comp
    shaders/passes/cull_previous.comp
    shaders/passes/forward.frag
    shaders/passes/gbuffer.frag
    shaders/passes/gbuffer.vert
    shaders/passes/highlight.frag
    shaders/passes/highlight.vert
    shaders/passes/hiz_downsample.comp
    shaders/passes/lighting.frag
    shaders/passes/shadow.frag
    shaders/passes/shadow.vert
    shaders/passes/tonemap.frag)

# --- world (EnTT ECS + RenderSync) -------------------------------------------
add_library(vkr_world STATIC
    engine/world/src/RenderSync.cpp
    engine/world/src/Serialization.cpp
    engine/world/src/TransformSystem.cpp
    engine/world/src/World.cpp)
target_include_directories(vkr_world PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/world/include")
target_link_libraries(vkr_world PUBLIC vkr_core vkr_asset vkr_render vkr_gpu entt glm)
vkwrap_apply_options(vkr_world)

# --- animation ----------------------------------------------------------------
add_library(vkr_animation STATIC
    engine/animation/src/AnimationSystem.cpp)
target_include_directories(vkr_animation PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/engine/animation/include")
target_link_libraries(vkr_animation PUBLIC vkr_core vkr_asset vkr_world)
vkwrap_apply_options(vkr_animation)

# --- input --------------------------------------------------------------------
add_library(vkr_input STATIC
    engine/input/src/Input.cpp)
target_include_directories(vkr_input PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/input/include")
target_link_libraries(vkr_input PUBLIC vkr_core SDL3::SDL3)
vkwrap_apply_options(vkr_input)

# --- runtime (engine main loop, camera rig) ----------------------------------
add_library(vkr_runtime STATIC
    engine/runtime/src/CameraController.cpp
    engine/runtime/src/Engine.cpp)
target_include_directories(vkr_runtime PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine/runtime/include")
target_link_libraries(vkr_runtime PUBLIC
    vkr_core vkr_platform vkr_gpu vkr_asset vkr_render vkr_world vkr_animation vkr_input
    SDL3::SDL3 glm)
vkwrap_apply_options(vkr_runtime)

# --- editor (Dear ImGui layer; never linked by games) ------------------------
add_library(vkr_editor STATIC
    editor/src/DebugUi.cpp
    editor/src/DebugUiAnimation.cpp
    editor/src/DebugUiDebug.cpp
    editor/src/DebugUiInspector.cpp
    editor/src/DebugUiPerf.cpp
    editor/src/DebugUiScene.cpp
    editor/src/ImGuiOverlay.cpp)
target_include_directories(vkr_editor PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/editor/include")
target_link_libraries(vkr_editor PUBLIC
    vkr_core vkr_platform vkr_gpu vkr_asset vkr_render vkr_world vkr_animation vkr_runtime
    vkw::vkwrap SDL3::SDL3
    PRIVATE imgui)
vkwrap_apply_options(vkr_editor)

# --- viewer application library ----------------------------------------------
add_library(vkr_viewer STATIC
    apps/viewer/Application.cpp
    apps/viewer/Options.cpp)
target_include_directories(vkr_viewer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/apps/viewer")
target_link_libraries(vkr_viewer PUBLIC vkr_editor vkr_runtime vkr_input vkr_core vkr_platform
    SDL3::SDL3)
vkwrap_apply_options(vkr_viewer)

# --- Executables ---------------------------------------------------------------
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

add_executable(vk_renderer apps/viewer/SdlMain.cpp)
target_link_libraries(vk_renderer PRIVATE vkr_viewer)
vkwrap_apply_options(vk_renderer)
add_subdirectory(examples/vintage_car)
add_subdirectory(examples/veach_ajar)
add_subdirectory(examples/animated_cube)
add_subdirectory(games/sample)
vkr_copy_runtime_dlls(vk_renderer)
