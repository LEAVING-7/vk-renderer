# Sample game executable: built only on the engine modules (runtime/world/
# render/asset/input), never on vkr_editor. Demonstrates EnTT prefab
# instantiation, fixed-step gameplay updates and rendering without ImGui.
add_executable(sample_game main.cpp)
target_compile_definitions(sample_game PRIVATE
    "VKR_DEFAULT_MODEL_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/../../examples/animated_cube/cube.gltf\"")
target_link_libraries(sample_game PRIVATE
    vkr_runtime vkr_animation vkr_world vkr_render vkr_gpu vkr_asset vkr_input
    vkr_platform vkr_core SDL3::SDL3 glm)
vkwrap_apply_options(sample_game)
if(TARGET KTX::ktx)
    add_custom_command(TARGET sample_game POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KTX::ktx>" "$<TARGET_FILE_DIR:sample_game>"
        VERBATIM)
endif()
