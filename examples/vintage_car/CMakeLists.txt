# Vintage-car example: runs the reusable vkr::Renderer library on the
# vintage-car scene downloaded by the top-level CMakeLists (pinned commit,
# build/assets/vintage-car/). Defaults to the extended variant (clearcoat
# paint + specular/transmission extensions over the same .bin); the shared
# SDL entry point in src/app/SdlMain.cpp presets the default model through
# VKR_DEFAULT_MODEL_PATH, and an explicit --model argument overrides it.
add_executable(vintage_car "${CMAKE_CURRENT_SOURCE_DIR}/../../apps/viewer/SdlMain.cpp")
target_compile_definitions(vintage_car PRIVATE
    "VKR_DEFAULT_MODEL_PATH=\"${VKR_VINTAGE_CAR_DIR}/vintage_car_extended.gltf\"")
target_link_libraries(vintage_car PRIVATE vkr_viewer)
vkwrap_apply_options(vintage_car)
vkr_copy_runtime_dlls(vintage_car)
