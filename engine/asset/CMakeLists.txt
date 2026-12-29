add_library(vkr_asset STATIC
    src/AssetRegistry.cpp
    src/EnvironmentBaker.cpp
    src/GltfLoader.cpp
    src/TextureLoader.cpp)
target_include_directories(vkr_asset PUBLIC "${PROJECT_SOURCE_DIR}/engine/asset/include")
target_link_libraries(vkr_asset PUBLIC vkr_core vkr_platform glm
    PRIVATE cgltf spng KTX::ktx)
vkwrap_apply_options(vkr_asset)
