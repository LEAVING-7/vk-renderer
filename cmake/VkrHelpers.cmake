# Shared CMake helpers used by the engine, editor, app and test targets.

# Copies the KTX/zstd runtime DLLs next to an executable so it starts from its
# own directory without extra PATH setup.
function(vkr_copy_runtime_dlls target)
    if(TARGET KTX::ktx)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:KTX::ktx>" "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
    if(TARGET zstd::libzstd_shared)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:zstd::libzstd_shared>" "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
endfunction()

# Creates an application executable with the shared SDL entry point. The
# entry translation unit is compiled into each executable so static-library
# link order cannot drop the platform WinMain/main symbol.
function(vkr_add_app target)
    add_executable(${target} ${ARGN} "${PROJECT_SOURCE_DIR}/engine/platform/src/SdlEntry.cpp")
    vkwrap_apply_options(${target})
    vkr_copy_runtime_dlls(${target})
endfunction()

# Embeds GLSL shaders as generated C headers. Mirrors vkwrap_embed_spirv but
# resolves sources and the include root from the repository root, so module
# CMakeLists can live in their own subdirectories. Shader names are relative to
# shaders/ (e.g. passes/gbuffer.frag).
function(vkr_embed_spirv target generated_dir)
    file(MAKE_DIRECTORY "${generated_dir}")
    set(outputs)
    foreach(shader IN LISTS ARGN)
        get_filename_component(shader_name "${shader}" NAME)
        string(REPLACE "." "_" symbol "${shader_name}")
        set(shader_path "${PROJECT_SOURCE_DIR}/shaders/${shader}")
        set(out "${generated_dir}/${symbol}_spv.h")
        set(dep "${out}.d")
        add_custom_command(
            OUTPUT "${out}"
            COMMAND "${VKWRAP_GLSLANG_VALIDATOR}" -V --target-env vulkan1.4
                    "-I${PROJECT_SOURCE_DIR}"
                    --depfile "${dep}"
                    --vn "${symbol}_spv"
                    -o "${out}" "${shader_path}"
            DEPENDS "${shader_path}" "${VKWRAP_GLSLANG_VALIDATOR}"
            DEPFILE "${dep}"
            COMMENT "SPIR-V header ${shader_name}"
            VERBATIM)
        list(APPEND outputs "${out}")
    endforeach()
    target_sources(${target} PRIVATE ${outputs})
    target_include_directories(${target} PRIVATE "${generated_dir}")
endfunction()
