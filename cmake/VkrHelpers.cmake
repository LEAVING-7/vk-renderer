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

# Registers a custom material type for a target. The material shader only
# implements EvaluateSurface (see shaders/include/vkr/surface.glsl); the
# engine pass templates provide the per-pass main entry points.
#
#   vkr_add_material(sample NAME dissolve SURFACE materials/dissolve.glsl
#     PASSES gbuffer shadow [ID dissolve] [PARAM_SIZE 16]
#     [BLEND opaque|masked|blend] [DOUBLE_SIDED])
#
# Generates SPIR-V headers plus vkr_material_<NAME>.h exposing
# vkr::generated::MakeMaterialType_<NAME>() -> MaterialTypeDesc.
function(vkr_add_material target)
    cmake_parse_arguments(MAT "DOUBLE_SIDED"
        "NAME;SURFACE;ID;PARAM_SIZE;BLEND" "PASSES" ${ARGN})
    if(NOT MAT_NAME OR NOT MAT_SURFACE)
        message(FATAL_ERROR "vkr_add_material requires NAME and SURFACE")
    endif()
    if(NOT MAT_ID)
        set(MAT_ID "${MAT_NAME}")
    endif()
    if(NOT MAT_PARAM_SIZE)
        set(MAT_PARAM_SIZE 0)
    endif()
    if(NOT MAT_BLEND)
        set(MAT_BLEND "opaque")
    endif()
    if(NOT MAT_PASSES)
        set(MAT_PASSES gbuffer shadow)
    endif()
    if(MAT_BLEND STREQUAL "opaque")
        set(blend_enum "BlendMode::kOpaque")
    elseif(MAT_BLEND STREQUAL "masked")
        set(blend_enum "BlendMode::kMasked")
    elseif(MAT_BLEND STREQUAL "blend")
        set(blend_enum "BlendMode::kBlend")
    else()
        message(FATAL_ERROR "vkr_add_material: unknown BLEND '${MAT_BLEND}'")
    endif()
    list(FIND MAT_PASSES "gbuffer" has_gbuffer)
    list(FIND MAT_PASSES "forward" has_forward)
    list(FIND MAT_PASSES "shadow" has_shadow)
    if(has_gbuffer GREATER -1)
        set(path_enum "ShadingPath::kDeferred")
    elseif(has_forward GREATER -1)
        set(path_enum "ShadingPath::kForward")
    else()
        message(FATAL_ERROR "vkr_add_material: PASSES must include gbuffer or forward")
    endif()
    if(MAT_DOUBLE_SIDED)
        set(double_sided "true")
    else()
        set(double_sided "false")
    endif()
    get_filename_component(surface_abs "${MAT_SURFACE}" ABSOLUTE
        BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT EXISTS "${surface_abs}")
        message(FATAL_ERROR "vkr_add_material: surface shader '${surface_abs}' not found")
    endif()

    get_filename_component(surface_dir "${surface_abs}" DIRECTORY)
    get_filename_component(surface_name "${surface_abs}" NAME)
    set(gen_dir "${CMAKE_BINARY_DIR}/generated/materials/${MAT_NAME}")
    file(MAKE_DIRECTORY "${gen_dir}")
    set(spv_headers)
    set(spv_symbols)
    set(generated_sources)
    set(surface_include "#include \"${surface_name}\"")

    set(glsl_extensions [=[
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require
]=])
    set(bindings_inc "#include \"shaders/common/bindings.glsl\"")

    # Helper macro-like list of (stage, symbol suffix, wrapper content, extra includes)
    set(sources_to_compile)
    if(has_gbuffer GREATER -1 OR has_forward GREATER -1)
        file(WRITE "${gen_dir}/${MAT_NAME}_mesh.vert"
"#version 460
${glsl_extensions}
${bindings_inc}
#include \"shaders/include/vkr/vertex_main.glsl\"
")
        list(APPEND sources_to_compile "mesh.vert")
    endif()
    if(has_gbuffer GREATER -1)
        file(WRITE "${gen_dir}/${MAT_NAME}_gbuffer.frag"
"#version 460
${glsl_extensions}
${bindings_inc}
#include \"shaders/common/brdf_core.glsl\"
#include \"shaders/common/material.glsl\"
${surface_include}
#include \"shaders/include/vkr/gbuffer_main.glsl\"
")
        list(APPEND sources_to_compile "gbuffer.frag")
    endif()
    if(has_forward GREATER -1)
        file(WRITE "${gen_dir}/${MAT_NAME}_forward.frag"
"#version 460
${glsl_extensions}
${bindings_inc}
#include \"shaders/common/pass_bindings.glsl\"
#include \"shaders/common/brdf.glsl\"
#include \"shaders/common/lighting.glsl\"
#include \"shaders/common/shadow.glsl\"
#include \"shaders/common/material.glsl\"
${surface_include}
#include \"shaders/include/vkr/forward_main.glsl\"
")
        list(APPEND sources_to_compile "forward.frag")
    endif()
    if(has_shadow GREATER -1)
        file(WRITE "${gen_dir}/${MAT_NAME}_shadow.vert"
"#version 460
${glsl_extensions}
${bindings_inc}
#include \"shaders/include/vkr/shadow_vertex_main.glsl\"
")
        file(WRITE "${gen_dir}/${MAT_NAME}_shadow.frag"
"#version 460
${glsl_extensions}
${bindings_inc}
#include \"shaders/common/material.glsl\"
${surface_include}
#include \"shaders/include/vkr/shadow_main.glsl\"
")
        list(APPEND sources_to_compile "shadow.vert" "shadow.frag")
    endif()

    foreach(src IN LISTS sources_to_compile)
        string(REPLACE "." "_" suffix "${src}")
        set(symbol "vkr_mat_${MAT_NAME}_${suffix}_spv")
        set(out "${gen_dir}/${symbol}.h")
        set(dep "${out}.d")
        set(wrapper "${gen_dir}/${MAT_NAME}_${src}")
        add_custom_command(
            OUTPUT "${out}"
            COMMAND "${VKWRAP_GLSLANG_VALIDATOR}" -V --target-env vulkan1.4
                    "-I${PROJECT_SOURCE_DIR}"
                    "-I${CMAKE_CURRENT_SOURCE_DIR}"
                    "-I${surface_dir}"
                    --depfile "${dep}"
                    --vn "${symbol}"
                    -o "${out}" "${wrapper}"
            DEPENDS "${wrapper}" "${surface_abs}" "${VKWRAP_GLSLANG_VALIDATOR}"
            DEPFILE "${dep}"
            COMMENT "SPIR-V header ${MAT_NAME}/${src}"
            VERBATIM)
        list(APPEND spv_headers "${out}")
        list(APPEND spv_symbols "${symbol}")
    endforeach()

    set(header "${gen_dir}/vkr_material_${MAT_NAME}.h")
    set(header_content
"#pragma once

#include <cstdint>
#include <span>

#include \"render/Material.hpp\"
")
    foreach(hdr IN LISTS spv_headers)
        get_filename_component(hdr_name "${hdr}" NAME)
        string(APPEND header_content "#include \"${hdr_name}\"\n")
    endforeach()
    string(APPEND header_content "
namespace vkr::generated {

inline auto MakeMaterialType_${MAT_NAME}() -> MaterialTypeDesc {
  MaterialTypeDesc desc;
  desc.id = \"${MAT_ID}\";
  desc.path = ${path_enum};
  desc.blend = ${blend_enum};
  desc.param_size = ${MAT_PARAM_SIZE};
  desc.double_sided = ${double_sided};
  desc.depth_write = true;
")
    foreach(src IN LISTS sources_to_compile)
        string(REPLACE "." "_" suffix "${src}")
        string(REPLACE ".vert" "" base "${src}")
        string(REPLACE ".frag" "" base "${base}")
        if(src STREQUAL "mesh.vert")
            set(pass_slot "kGBuffer")
            set(sym "vkr_mat_${MAT_NAME}_mesh_vert_spv")
        elseif(src STREQUAL "gbuffer.frag")
            set(pass_slot "kGBuffer")
            set(sym "vkr_mat_${MAT_NAME}_gbuffer_frag_spv")
        elseif(src STREQUAL "forward.frag")
            set(pass_slot "kForward")
            set(sym "vkr_mat_${MAT_NAME}_forward_frag_spv")
        elseif(src STREQUAL "shadow.vert")
            continue()
        elseif(src STREQUAL "shadow.frag")
            set(pass_slot "kShadow")
            set(sym "vkr_mat_${MAT_NAME}_shadow_frag_spv")
        endif()
        if(pass_slot STREQUAL "kShadow")
            set(vert_sym "vkr_mat_${MAT_NAME}_shadow_vert_spv")
        else()
            set(vert_sym "vkr_mat_${MAT_NAME}_mesh_vert_spv")
        endif()
        string(APPEND header_content "  desc.variants[static_cast<std::size_t>(PassKind::${pass_slot})] = ShaderVariant{
      .vert = std::span<const std::uint32_t>(${vert_sym}, sizeof(${vert_sym}) / sizeof(${vert_sym}[0])),
      .frag = std::span<const std::uint32_t>(${sym}, sizeof(${sym}) / sizeof(${sym}[0])),
  };
")
    endforeach()
    string(APPEND header_content "  return desc;
}

}  // namespace vkr::generated
")
    file(WRITE "${header}" "${header_content}")
    target_sources(${target} PRIVATE ${spv_headers} "${header}")
    target_include_directories(${target} PRIVATE "${gen_dir}")
endfunction()
