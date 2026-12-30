# Sample game executable: built only on the engine modules (runtime/world/
# render/asset/input), never on vkr_editor. Demonstrates EnTT prefab
# instantiation, fixed-step gameplay updates and rendering without ImGui.
vkr_add_app(sample_game main.cpp)
target_compile_definitions(sample_game PRIVATE
    "VKR_DEFAULT_MODEL_PATH=\"${PROJECT_SOURCE_DIR}/assets/animated_cube/cube.gltf\"")
target_link_libraries(sample_game PRIVATE
    vkr_runtime vkr_animation vkr_world vkr_render vkr_gpu vkr_asset vkr_input
    vkr_platform vkr_core SDL3::SDL3 glm)
vkr_add_material(sample_game NAME dissolve SURFACE shaders/dissolve.glsl
    PASSES gbuffer shadow PARAM_SIZE 32 BLEND masked)
