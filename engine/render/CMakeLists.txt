# Renderer core: no SDL, no world, no editor dependencies.
add_library(vkr_render STATIC
    src/Capture.cpp
    src/DrawList.cpp
    src/FrameResources.cpp
    src/FrameGraph.cpp
    src/MaterialRegistry.cpp
    src/BuiltinMaterials.cpp
    src/PassLayouts.cpp
    src/Renderer.cpp
    src/RenderTargets.cpp
    src/RenderWorld.cpp
    src/ShadowCascades.cpp
    src/passes/AoPass.cpp
    src/passes/BloomPass.cpp
    src/passes/CullPass.cpp
    src/passes/GBufferPass.cpp
    src/passes/HiZPass.cpp
    src/passes/LightClusterPass.cpp
    src/passes/LightingPass.cpp
    src/passes/ShadowPass.cpp
    src/passes/SkyPass.cpp
    src/passes/TaaPass.cpp
    src/passes/TonemapPass.cpp
    src/passes/TransparentPass.cpp)
target_include_directories(vkr_render PUBLIC "${PROJECT_SOURCE_DIR}/engine/render/include")
target_link_libraries(vkr_render PUBLIC vkr_core vkr_gpu vkr_asset glm)
target_include_directories(vkr_render PRIVATE "${CMAKE_BINARY_DIR}/generated/gpu")
vkwrap_apply_options(vkr_render)
vkr_embed_spirv(vkr_render "${CMAKE_BINARY_DIR}/generated/render"
    passes/ao.frag
    passes/bloom_downsample.frag
    passes/bloom_prefilter.frag
    passes/bloom_upsample.frag
    passes/cluster_build.comp
    passes/cull_frustum.comp
    passes/cull_occlusion.comp
    passes/cull_previous.comp
    passes/forward.frag
    passes/gbuffer.frag
    passes/gbuffer.vert
    passes/highlight.frag
    passes/highlight.vert
    passes/hiz_downsample.comp
    passes/lighting.frag
    passes/shadow.frag
    passes/shadow.vert
    passes/shadow_depth.frag
    passes/sky.frag
    passes/sky.vert
    passes/taa.frag
    passes/tonemap.frag)
