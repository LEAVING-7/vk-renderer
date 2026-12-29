# Pinned sample scene downloads from gltf-research-scenes, included by the
# top-level CMakeLists.txt. Assets land in build/assets/<scene_dir>/ and can
# be opened in the single viewer via
#   vk_renderer.exe --model build/assets/<scene_dir>/<file>.gltf

set(VKR_SCENE_COMMIT fef8fc621b92067ca9b6daf8e469d94ae4c6d75a)

# All build configurations (build/win-clang-debug, build/win-clang-release,
# ...) share one asset cache under build/assets/ instead of downloading the
# same scenes into every binary dir. Override with -DVKR_ASSETS_DIR=....
set(VKR_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/assets" CACHE PATH
    "Directory holding the pinned scene downloads shared by all build configurations")

# Downloads one <scene>/gltf/<asset> file into build/assets/<scene_dir>/,
# reusing it only when its SHA256 still matches (an interrupted download can
# leave an empty/partial file behind). .bin files are Git-LFS-tracked in
# that repository: media.githubusercontent.com serves the real payload
# while raw.githubusercontent.com returns the LFS pointer text; small .gltf
# files are not LFS and 404 on the media host, so they come from raw.
function(vkr_download_scene_asset scene_dir asset sha256)
    set(asset_path "${VKR_ASSETS_DIR}/${scene_dir}/${asset}")
    set(asset_ok OFF)
    if(EXISTS "${asset_path}")
        file(SHA256 "${asset_path}" asset_existing_sha256)
        if(asset_existing_sha256 STREQUAL sha256)
            set(asset_ok ON)
        else()
            file(REMOVE "${asset_path}")
        endif()
    endif()
    if(NOT asset_ok)
        if(asset MATCHES "\\.bin$")
            set(asset_url "https://media.githubusercontent.com/media/ErfanMo77/gltf-research-scenes/${VKR_SCENE_COMMIT}/scenes/${scene_dir}/gltf/${asset}")
        else()
            set(asset_url "https://raw.githubusercontent.com/ErfanMo77/gltf-research-scenes/${VKR_SCENE_COMMIT}/scenes/${scene_dir}/gltf/${asset}")
        endif()
        file(DOWNLOAD
            "${asset_url}"
            "${asset_path}"
            EXPECTED_HASH "SHA256=${sha256}"
            TLS_VERIFY ON
            STATUS asset_status)
        list(GET asset_status 0 asset_code)
        list(GET asset_status 1 asset_message)
        if(NOT asset_code EQUAL 0)
            message(FATAL_ERROR "failed to download ${asset}: ${asset_message}")
        endif()
    endif()
endfunction()

set(VKR_VINTAGE_CAR_DIR "${VKR_ASSETS_DIR}/vintage-car")
vkr_download_scene_asset(vintage-car vintage_car_core.gltf
    ab5d64efd7e3680dd1a8ee765df18b50851256ea6d0f68d23f1281000c0530d1)
vkr_download_scene_asset(vintage-car vintage_car_extended.gltf
    d46c8fed9d3e8d1627bbc9590f02e5942ed84d71adbab785a2c621f3b882eee2)
vkr_download_scene_asset(vintage-car vintage_car.bin
    8d13d6d614df0d75c3c22b61560f1c23ee15635093f72dcfa93ada091cd4e73d)

set(VKR_VEACH_AJAR_DIR "${VKR_ASSETS_DIR}/veach-ajar")
vkr_download_scene_asset(veach-ajar veach_ajar_core.gltf
    6c4b3769b8097f2995bf3a9dd3cbe8fadae7b8c4411b4846fc139e7bbc08ddee)
vkr_download_scene_asset(veach-ajar veach_ajar.bin
    8aaa040a94ffd33cbaedc7b0297da63f6836f4d1c599c8c5429d9501ef4a1a1f)
