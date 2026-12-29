add_library(vkr_input STATIC src/Input.cpp)
target_include_directories(vkr_input PUBLIC "${PROJECT_SOURCE_DIR}/engine/input/include")
target_link_libraries(vkr_input PUBLIC vkr_core SDL3::SDL3)
vkwrap_apply_options(vkr_input)
