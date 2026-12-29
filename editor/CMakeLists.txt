# Dear ImGui editor layer; games must never link this library.
add_library(vkr_editor STATIC
    src/DebugUi.cpp
    src/DebugUiAnimation.cpp
    src/DebugUiDebug.cpp
    src/DebugUiInspector.cpp
    src/DebugUiPerf.cpp
    src/DebugUiScene.cpp
    src/ImGuiOverlay.cpp)
target_include_directories(vkr_editor PUBLIC "${PROJECT_SOURCE_DIR}/editor/include")
target_link_libraries(vkr_editor PUBLIC
    vkr_core vkr_platform vkr_gpu vkr_asset vkr_render vkr_world vkr_animation vkr_runtime
    vkw::vkwrap SDL3::SDL3
    PRIVATE imgui)
vkwrap_apply_options(vkr_editor)
