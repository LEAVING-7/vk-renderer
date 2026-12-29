add_library(vkr_gpu STATIC
    src/BindlessResources.cpp
    src/DeletionQueue.cpp
    src/EnvironmentBaker.cpp
    src/FrameLoop.cpp
    src/GpuContext.cpp
    src/GpuProfiler.cpp
    src/MaterialTable.cpp
    src/Screenshot.cpp)
target_include_directories(vkr_gpu PUBLIC "${PROJECT_SOURCE_DIR}/engine/gpu/include")
target_link_libraries(vkr_gpu PUBLIC vkr_core vkr_platform vkr_asset vkw::vkwrap SDL3::SDL3)
vkwrap_apply_options(vkr_gpu)
vkr_embed_spirv(vkr_gpu "${CMAKE_BINARY_DIR}/generated/gpu"
    passes/bake_dfg.frag
    passes/bake_irradiance.frag
    passes/bake_prefilter.frag
    passes/fullscreen.vert)
