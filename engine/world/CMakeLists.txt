# EnTT ECS world + RenderSync bridge.
add_library(vkr_world STATIC
    src/RenderSync.cpp
    src/SceneSchema.cpp
    src/Serialization.cpp
    src/TransformSystem.cpp
    src/World.cpp)
target_include_directories(vkr_world PUBLIC "${PROJECT_SOURCE_DIR}/engine/world/include")
target_link_libraries(vkr_world PUBLIC vkr_core vkr_asset vkr_render vkr_gpu entt glm
    PRIVATE glaze)
vkwrap_apply_options(vkr_world)
