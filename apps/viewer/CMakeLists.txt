# Viewer editor composition root, plus the single viewer executable. Scenes
# and models are selected at runtime via --model/--scene rather than separate
# targets.
add_library(vkr_viewer STATIC
    Application.cpp
    Options.cpp)
target_include_directories(vkr_viewer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(vkr_viewer PUBLIC vkr_editor vkr_runtime vkr_input vkr_core vkr_platform
    SDL3::SDL3)
vkwrap_apply_options(vkr_viewer)

vkr_add_app(vk_renderer Main.cpp)
target_link_libraries(vk_renderer PRIVATE vkr_viewer)
set_target_properties(vk_renderer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
