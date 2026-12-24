cmake_minimum_required(VERSION 3.31)
project(vk-renderer VERSION 0.3.0 LANGUAGES C CXX)

# Toolchain policy mirrors vkwrap: clang++ (MSVC ABI target), C++23.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(WARNING "Expected clang++, got ${CMAKE_CXX_COMPILER_ID} (${CMAKE_CXX_COMPILER})")
endif()

# Submodules/toolchain (vkwrap, SDL3, ImGui, ..., KTX) and the pinned scene
# downloads live in their own modules.
include(cmake/ThirdParty.cmake)
include(cmake/SceneAssets.cmake)

# --- Renderer library ---------------------------------------------------------
add_library(vkr_renderer STATIC
    src/asset/EnvironmentBaker.cpp
    src/asset/GltfLoader.cpp
    src/asset/TextureLoader.cpp
    src/app/Application.cpp
    src/app/InputRouter.cpp
    src/app/Options.cpp
    src/render/Renderer.cpp
    src/core/Log.cpp
    src/gpu/BindlessResources.cpp
    src/gpu/DeletionQueue.cpp
    src/gpu/EnvironmentBaker.cpp
    src/gpu/FrameLoop.cpp
    src/gpu/GpuContext.cpp
    src/gpu/GpuProfiler.cpp
    src/gpu/MaterialTable.cpp
    src/platform/FileMapping.cpp
    src/platform/Screenshot.cpp
    src/platform/Window.cpp
    src/render/Capture.cpp
    src/render/DrawList.cpp
    src/render/FrameResources.cpp
    src/render/PassLayouts.cpp
    src/render/RenderScene.cpp
    src/render/RenderTargets.cpp
    src/render/ShadowCascades.cpp
    src/render/passes/AoPass.cpp
    src/render/passes/CullPass.cpp
    src/render/passes/DepthPrepassPass.cpp
    src/render/passes/GBufferPass.cpp
    src/render/passes/HiZPass.cpp
    src/render/passes/LightingPass.cpp
    src/render/passes/ShadowPass.cpp
    src/render/passes/TonemapPass.cpp
    src/render/passes/TransparentPass.cpp
    src/render/passes/UiPass.cpp
    src/scene/AnimationPlayer.cpp
    src/scene/CameraController.cpp
    src/scene/Scene.cpp
    src/ui/DebugUi.cpp
    src/ui/DebugUiAnimation.cpp
    src/ui/DebugUiDebug.cpp
    src/ui/DebugUiInspector.cpp
    src/ui/DebugUiPerf.cpp
    src/ui/DebugUiScene.cpp)
target_include_directories(vkr_renderer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(vkr_renderer PUBLIC vkw::vkwrap SDL3::SDL3 glm
    PRIVATE cgltf spng imgui KTX::ktx)
vkwrap_apply_options(vkr_renderer)
vkwrap_embed_spirv(vkr_renderer "${CMAKE_CURRENT_BINARY_DIR}/generated"
    shaders/passes/ao.frag
    shaders/passes/bake_dfg.frag
    shaders/passes/bake_irradiance.frag
    shaders/passes/bake_prefilter.frag
    shaders/passes/cull_frustum.comp
    shaders/passes/cull_occlusion.comp
    shaders/passes/depth_prepass.frag
    shaders/passes/forward.frag
    shaders/passes/fullscreen.vert
    shaders/passes/gbuffer.frag
    shaders/passes/gbuffer.vert
    shaders/passes/highlight.frag
    shaders/passes/highlight.vert
    shaders/passes/hiz_downsample.comp
    shaders/passes/lighting.frag
    shaders/passes/shadow.frag
    shaders/passes/shadow.vert
    shaders/passes/tonemap.frag)

# --- Executables ---------------------------------------------------------------
add_executable(vk_renderer src/app/SdlMain.cpp)
target_link_libraries(vk_renderer PRIVATE vkr_renderer)
vkwrap_apply_options(vk_renderer)
add_subdirectory(examples/vintage_car)
add_subdirectory(examples/veach_ajar)
add_subdirectory(examples/animated_cube)
if(TARGET KTX::ktx)
    add_custom_command(TARGET vk_renderer POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KTX::ktx>" "$<TARGET_FILE_DIR:vk_renderer>"
        VERBATIM)
endif()
