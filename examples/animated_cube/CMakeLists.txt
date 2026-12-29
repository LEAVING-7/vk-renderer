# Animated-cube example: runs the reusable vkr::Renderer library on the
# in-repo generated cube.gltf (spin + bob + step-scale animation, no
# download). Use the Animation window to play/scrub it, or --anim-time <t>
# to start at a fixed pose. An explicit --model argument overrides the
# preset default at runtime.
add_executable(animated_cube "${CMAKE_CURRENT_SOURCE_DIR}/../../apps/viewer/SdlMain.cpp")
target_compile_definitions(animated_cube PRIVATE
    "VKR_DEFAULT_MODEL_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/cube.gltf\"")
target_link_libraries(animated_cube PRIVATE vkr_viewer)
vkwrap_apply_options(animated_cube)
if(TARGET KTX::ktx)
    add_custom_command(TARGET animated_cube POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KTX::ktx>" "$<TARGET_FILE_DIR:animated_cube>"
        VERBATIM)
endif()
