# vk-renderer

基于 [vkwrap](https://github.com/LEAVING-7/vkwrap) 与 SDL3 的 Vulkan 1.4 glTF 渲染器：
cgltf 解析 glTF/GLB，PNG（libspng）与 KTX2（libktx）作为材质纹理，GLM 处理线性代数，
Glaze 处理 JSON 序列化/反序列化，Dear ImGui 提供调试 UI。渲染管线包含紧凑 GBuffer Deferred、屏幕空间 AO、
正式 IBL（SH9 辐照度 + GGX 预滤波 cubemap + DFG LUT）、3 级级联阴影、
clustered 点光源/聚光灯直接光照、透明前向混合、独立 Sky 环境背景、TAA 时间抗锯齿与 HDR Bloom、
ACES + sRGB tonemap，以及 compute 视锥剔除 + Hi-Z 遮挡剔除驱动的
`vkCmdDrawIndexedIndirectCount` 多绘制路径。

`vkr_renderer` 是唯一的通用查看器/编辑器可执行文件，通过命令行参数选择模型或场景；
`.vkrscene` 使用 Glaze JSON 格式，配套 schema 位于 `schemas/vkrscene.schema.json`。
configure 时下载/校验的 gltf-research-scenes 示例资源缓存到 `build/assets/`，也可直接
加载仓库自带的 `assets/animated_cube/`。

```powershell
git submodule update --init --recursive
cmake --preset win-clang-debug
cmake --build build/win-clang-debug
# 加载自带示例模型（渲染器调试 UI；LMB 旋转 / RMB 平移 / 滚轮缩放）
.\build\win-clang-debug\vk_renderer.exe --model assets\animated_cube\cube.gltf
# 或加载下载的示例资源
.\build\win-clang-debug\vk_renderer.exe --model build\assets\vintage-car\vintage_car_extended.gltf --turntable
.\build\win-clang-debug\vk_renderer.exe --model build\assets\veach-ajar\veach_ajar_core.gltf
# 通用查看器：--model 加载任意 .gltf/.glb，--scene 加载 .vkrscene，--no-ui 隐藏调试界面
.\build\win-clang-debug\vk_renderer.exe --model <scene.gltf>
```

KTX 通过本机安装的 KTX-Software CMake 包引入（不使用子模块），可用
`-DKTX_DIR=...` 或 `KTX_SDK` 环境变量指向其 `lib/cmake/ktx` 目录。

完整模块划分、命令行参数、渲染与资源生命周期说明及后续 TODO 见 [AGENTS.md](AGENTS.md)。
