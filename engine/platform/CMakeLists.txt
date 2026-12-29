add_library(vkr_platform STATIC
    src/FileMapping.cpp
    src/Window.cpp)
target_include_directories(vkr_platform PUBLIC "${PROJECT_SOURCE_DIR}/engine/platform/include")
target_link_libraries(vkr_platform PUBLIC vkr_core SDL3::SDL3 vkwrap_volk)
vkwrap_apply_options(vkr_platform)
