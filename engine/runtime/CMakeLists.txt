# Runtime: engine main loop and camera rig.
add_library(vkr_runtime STATIC
    src/CameraController.cpp
    src/Engine.cpp)
target_include_directories(vkr_runtime PUBLIC "${PROJECT_SOURCE_DIR}/engine/runtime/include")
target_link_libraries(vkr_runtime PUBLIC
    vkr_core vkr_platform vkr_gpu vkr_asset vkr_render vkr_world vkr_animation vkr_input
    SDL3::SDL3 glm)
vkwrap_apply_options(vkr_runtime)
