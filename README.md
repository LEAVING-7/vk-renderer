# vk-renderer

基于 [vkwrap](https://github.com/LEAVING-7/vkwrap) 与 SDL3 的 Vulkan glTF 渲染器：
用 cgltf 导入 glTF 场景，PNG（libspng）与 KTX2（本机 libktx）作为材质纹理，
GLM 做线性代数，Dear ImGui 提供调试 UI。核心渲染代码在 `vkr_renderer` 库中，
`examples/vintage_car` 调用它渲染 gltf-research-scenes 的 vintage-car 场景
（configure 时按锁定提交下载 core 变体到 `build/.../assets/vintage-car/`）。

```powershell
git submodule update --init --recursive
cmake --preset win-clang-debug
cmake --build build/win-clang-debug
# vintage-car 示例（渲染器自带调试 UI，LMB 轨道 / RMB 平移 / 滚轮缩放）
.\build\win-clang-debug\examples\vintage_car\vintage_car.exe
# 通用查看器：--model 加载任意 .gltf/.glb，--no-ui 隐藏调试界面
.\build\win-clang-debug\vk_renderer.exe --model <scene.gltf>
```

KTX 通过本机安装的 KTX-Software CMake 包接入（不使用子模块）；找不到时用
`-DKTX_DIR=...` 或 `KTX_SDK` 环境变量指向其 `lib/cmake/ktx` 目录。

详细依赖、构建、目录结构与实现说明见 [AGENTS.md](AGENTS.md)。
