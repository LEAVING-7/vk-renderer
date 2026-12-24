# vk-renderer

基于 [vkwrap](https://github.com/LEAVING-7/vkwrap) 与 SDL3 的 Vulkan 1.4 glTF 渲染器：
cgltf 解析 glTF/GLB，PNG（libspng）与 KTX2（libktx）作为材质纹理，GLM 处理线性代数，
Dear ImGui 提供调试 UI。渲染管线包含紧凑 GBuffer Deferred、屏幕空间 AO、
正式 IBL（SH9 辐照度 + GGX 预滤波 cubemap + DFG LUT）、3 级级联阴影、
透明前向混合、ACES + sRGB tonemap，以及 compute 视锥剔除 + Hi-Z 遮挡剔除驱动的
`vkCmdDrawIndexedIndirectCount` 多绘制路径。

`vkr_renderer` 是通用查看器；`examples/vintage_car`、`examples/veach_ajar`、
`examples/animated_cube` 复用同一渲染器库，并在 configure 时下载/校验所需的
gltf-research-scenes 资源（缓存到 `build/assets/`）。

```powershell
git submodule update --init --recursive
cmake --preset win-clang-debug
cmake --build build/win-clang-debug
# vintage-car 示例（渲染器调试 UI；LMB 旋转 / RMB 平移 / 滚轮缩放）
.\build\win-clang-debug\examples\vintage_car\vintage_car.exe
# 通用查看器：--model 加载任意 .gltf/.glb，--no-ui 隐藏调试界面
.\build\win-clang-debug\vk_renderer.exe --model <scene.gltf>
```

KTX 通过本机安装的 KTX-Software CMake 包引入（不使用子模块），可用
`-DKTX_DIR=...` 或 `KTX_SDK` 环境变量指向其 `lib/cmake/ktx` 目录。

完整模块划分、命令行参数、渲染与资源生命周期说明及后续 TODO 见 [AGENTS.md](AGENTS.md)。
