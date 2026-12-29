add_executable(vkr_tests
    TestMain.cpp
    CoreTests.cpp
    WorldTests.cpp
    RenderTests.cpp
    AssetAnimationTests.cpp
    SerializationTests.cpp)
target_link_libraries(vkr_tests PRIVATE
    vkr_core vkr_asset vkr_render vkr_world vkr_animation glm doctest)
target_compile_definitions(vkr_tests PRIVATE VKR_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
vkwrap_apply_options(vkr_tests)

add_test(NAME vkr_tests COMMAND vkr_tests)

vkr_copy_runtime_dlls(vkr_tests)
