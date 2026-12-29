# Veach-ajar example: runs the reusable vkr::Renderer library on the
# veach-ajar scene (room with an ajar door, glass and emissive light panel,
# embedded PNG textures) downloaded by the top-level CMakeLists (pinned
# commit, build/assets/veach-ajar/). Exercises transparent BLEND materials
# and emissive surfaces alongside the vintage-car example. An explicit
# --model argument overrides the preset default at runtime.
add_executable(veach_ajar "${CMAKE_CURRENT_SOURCE_DIR}/../../apps/viewer/SdlMain.cpp")
target_compile_definitions(veach_ajar PRIVATE
    "VKR_DEFAULT_MODEL_PATH=\"${VKR_VEACH_AJAR_DIR}/veach_ajar_core.gltf\"")
target_link_libraries(veach_ajar PRIVATE vkr_viewer)
vkwrap_apply_options(veach_ajar)
if(TARGET KTX::ktx)
    add_custom_command(TARGET veach_ajar POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KTX::ktx>" "$<TARGET_FILE_DIR:veach_ajar>"
        VERBATIM)
endif()
