add_library(vkr_animation STATIC src/AnimationSystem.cpp)
target_include_directories(vkr_animation PUBLIC
    "${PROJECT_SOURCE_DIR}/engine/animation/include")
target_link_libraries(vkr_animation PUBLIC vkr_core vkr_asset vkr_world)
vkwrap_apply_options(vkr_animation)
