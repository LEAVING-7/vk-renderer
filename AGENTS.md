# vk-renderer 项目说明（AGENTS.md）

本文档记录项目结构、依赖、构建方式、实现约定与注意事项，供开发与自动化代理参考。
面向用户的简介见 `README.md`。

## 项目定位

基于 `vkwrap`（Vulkan 1.4 薄封装）的 glTF 渲染器：SDL3 窗口 + swapchain +
深度附件动态渲染，cgltf 导入场景、PNG/KTX2 材质纹理、GLM 线性代数、Dear
ImGui 调试 UI。渲染管线为 Deferred + Forward 透明 + 正式 IBL + 级联阴影 +
屏幕空间 AO + ACES/sRGB tonemap，并带 compute 视锥剔除与 Hi-Z 遮挡剔除。

- 静态库 `vkr_renderer` 按层拆分：
  - `platform/`：`Window`（SDL 窗口与像素尺寸）、`FileMapping`、`Screenshot`。
  - `gpu/`：`GpuContext`（实例/设备/表面/分配器/上传器 + 全局 bindless 与材质表 +
    IBL 预计算 + 删除队列）、`FrameLoop`（swapchain、FrameSync、命令池）、
    `DeletionQueue`（按 timeline 延迟销毁）、`BindlessResources`/`SlotPool`、
    `GpuProfiler`、`EnvironmentBaker`（GPU 烘焙）、`MaterialTable`（全局 BDA 材质表）。
  - `asset/`：`ModelData`（不可变资产）、`GltfLoader`、`TextureLoader`、
    `EnvironmentBaker`（程序化环境与 SH9 系数，纯 CPU，不含 Vulkan 对象）。
  - `scene/`：`Scene`（SoA 运行时实例/世界矩阵脏缓存）、`Transform`、`Light`、
    `CameraController`、`AnimationPlayer`。
  - `render/`：`Renderer`、`RenderScene`（场景 GPU 资源）、`RenderTargets`（含 Hi-Z
    mip 链）、`FrameResources`、`DrawList`、`PassLayouts`、`ShadowCascades`、`Capture`，
    以及 `passes/` 下的普通类 pass（无虚基类）。
  - `ui/`：`DebugUi*`。
  - `app/`：`Application`（组合根，持有窗口/上下文/模型/场景/相机/动画/UI）、
    `Options`、`InputRouter`、`SdlMain.cpp`。
- `src/app/SdlMain.cpp` 只定义 `SDL_MAIN_USE_CALLBACKS` 入口并把四个 SDL 回调转发给
  `vkr::Application`；`SDL_Init(SDL_INIT_VIDEO)` 由该入口负责，其余模块假设视频子系统
  已初始化。SDL main 脚手架与渲染器完全隔离，不提供传统 `main()`。
- 顶层 `vk_renderer` 是通用 glTF 查看器（`--model <path>` 必填，可用
  `--no-ui` 隐藏调试界面）；`examples/vintage_car`、`examples/veach_ajar`、
  `examples/animated_cube` 调用同一渲染器库，通过 `VKR_DEFAULT_MODEL_PATH` 预设场景。

## Submodule

依赖均从 GitHub 上游拉取并固定在具体提交：

| 路径 | 上游 | 版本 |
| --- | --- | --- |
| `third_party/vkwrap` | `https://github.com/LEAVING-7/vkwrap.git` | `7bcaa3b`（main） |
| `third_party/SDL` | `https://github.com/libsdl-org/SDL.git` | `release-3.4.22`（`4efb4a0`） |
| `third_party/cgltf` | `https://github.com/jkuhlmann/cgltf.git` | `85cd623` |
| `third_party/glm` | `https://github.com/g-truc/glm.git` | `6f14f47`（GLM 1.0 系） |
| `third_party/libspng` | `https://github.com/randy408/libspng.git` | `8dc9b96` |
| `third_party/zlib` | `https://github.com/madler/zlib.git` | `3a4e515` |
| `third_party/imgui` | `https://github.com/ocornut/imgui.git` | `db0f247`（1.93.2 WIP） |

KTX 不使用子模块：通过 `find_package(KTX)` 使用本机安装的 KTX-Software
CMake 包（默认提示路径 `D:/MyPrograms/KTX-Software`，可用 `KTX_DIR` 缓存变量
或 `KTX_SDK` 环境变量覆盖），运行时把 `ktx.dll` 复制到可执行文件旁。

首次 clone 未递归时执行：

```powershell
git submodule update --init --recursive
```

zlib 与 libspng 是静态自建目标（`ZLIB::ZLIBSTATIC` + 手动 `spng` 目标，
不用 libspng 自带 CMake 的系统 ZLIB `find_package`），glm/cgltf/imgui 为
INTERFACE/静态目标在顶层 CMakeLists 定义。

## 依赖与工具链

- Vulkan SDK 1.4（`VULKAN_SDK` 环境变量，提供头文件、Volk、VMA、SPIRV-Reflect 与
  `glslangValidator`）
- 本机 KTX-Software（提供 `KTX::ktx` 共享库与 `ktx.dll`，见上）
- CMake ≥ 3.31、Ninja、`clang++`（MSVC ABI，C++23）
- SDL3 通过官方 CMake 按子系统裁剪：`SDL_SHARED=OFF`、`SDL_STATIC=ON`，关闭
  audio / gpu / render / camera / joystick / haptic / hidapi / power / sensor / dialog /
  tray / opengl / opengles，以及 `SDL_DUMMYVIDEO` / `SDL_OFFSCREEN`，只保留 video
  （仅 Windows 驱动）+ Vulkan（以及 events/timer 等基础模块），链接 `SDL3::SDL3` 静态库。
  不在项目内维护自有的 SDL 源码清单或构建脚本。
- `vkwrap_embed_spirv` 通过 `glslangValidator --depfile` + CMake `DEPFILE` 跟踪
  `shaders/common/*.glsl` 等 include 依赖，修改公共 GLSL 会触发相关 shader 重编。

## 构建与运行

```powershell
cmake --preset win-clang-debug
cmake --build build/win-clang-debug

# vintage-car 示例（configure 时按锁定提交下载到 build/assets/vintage-car/，
# .bin 经 media.githubusercontent.com 取 LFS 真实内容并校验 SHA256）
.\build\win-clang-debug\examples\vintage_car\vintage_car.exe

# 通用查看器加载任意 .gltf/.glb
.\build\win-clang-debug\vk_renderer.exe --model <scene.gltf>

# 渲染 N 帧后退出（常与 --no-ui / 截图组合做冒烟验证）
.\build\win-clang-debug\examples\vintage_car\vintage_car.exe --frames 60 --no-ui

# 使用 Vulkan SDK 的 VK_LAYER_LUNARG_screenshot 抓帧（输出 <dir>/<frame>.ppm）
.\build\win-clang-debug\examples\vintage_car\vintage_car.exe --frames 3 `
  --screenshot 0 --screenshot-dir shots

# Release 构建
cmake --preset win-clang-release
cmake --build build/win-clang-release
```

### 命令行参数

- `--model <path>`：要加载的 glTF/GLB 路径（查看器必填；示例预置 vintage-car，
  显式参数可覆盖）。
- `--frames <N>`：提交并呈现 N 帧后正常退出；缺省或 `0` 表示持续运行到窗口关闭或按 ESC。
- `--no-ui`：隐藏 ImGui 调试界面（F1 也可切换）。
- `--fps`：启动时即切入 FPS 自由飞行相机（运行时也可用调试窗口单选或 `C` 键切换）。
- `--debug-view <0-5>`：初始调试显示模式（0 光照 PBR / 1 基色 / 2 世界法线 / 3 金属度 /
  4 粗糙度 / 5 世界空间棋盘格），也可在调试窗口切换。
- `--turntable`：启动即开启轨道模式自动旋转（转盘展示）。
- `--no-shadows`：禁用方向光级联阴影（默认开启，调试窗口也可切换）。
- `--anim-time <sec>`：启动时把首个动画定位到指定时间（静态姿势验证用）。
- `--capture`：第一帧后回读交换链写出 `screenshot_ui_<n>.ppm`（调试窗口按钮同功能）。
- `--screenshot <frames>`：传给截图层的帧列表，例如 `0`、`1,3`、`0-4-2` 或 `all`。
- `--screenshot-dir <dir>`：截图输出目录，默认当前工作目录，不存在时自动创建。
- `--screenshot-format <format>`：截图层色彩格式设置，默认使用 swapchain 色彩空间。

旧的 `--draw-mode instanced` 与 `Draw: instanced` 已删除：绘制路径统一为 GPU culling
驱动的 indirect multi-draw（`vkCmdDrawIndexedIndirectCount`，instance/cull metadata
通过 BDA 读取）。`RenderSettings::occlusion_culling`（调试窗口 “Hi-Z occlusion cull”）
默认关闭（过渡期用于对比计时），线框模式或设备不支持 `R32_SFLOAT` storage image 时
自动退回仅视锥剔除路径。

## 目录结构

```
CMakeLists.txt        顶层构建：include cmake/ 模块 + vkr_renderer 库 + 可执行目标
CMakePresets.json     win-clang-debug / win-clang-release
cmake/
  ThirdParty.cmake    子模块与第三方目标（vkwrap/SDL/ImGui/zlib/spng/KTX 等）
  SceneAssets.cmake   固定提交的场景资源下载与 SHA256 校验
src/
  app/                 SdlMain.cpp（SDL_MAIN_USE_CALLBACKS 入口）、Application.*（组合根/换模）、InputRouter.*（SDL 事件→相机/UI）、Options.*（命令行解析）
  platform/            Window.*（SDL 窗口/像素尺寸/DPI）、FileMapping.*、Screenshot.*
  gpu/                 GpuContext.*、FrameLoop.*、DeletionQueue.*、BindlessResources.*、SlotPool.hpp、GpuProfiler.*、EnvironmentBaker.*、MaterialTable.*
  asset/               ModelData.hpp、GltfLoader.*、TextureLoader.*、EnvironmentBaker.*（CPU 环境与 SH9）
  scene/               Scene.*（SoA 实例/世界矩阵脏缓存）、Transform.hpp、Light.hpp、AnimationPlayer.*、CameraController.*
  render/              Renderer.*、RenderScene.*、RenderTargets.*、FrameResources.*、DrawList.*、PassLayouts.*、ShadowCascades.*、Capture.*、ShaderLayout.hpp
    passes/            CullPass、ShadowPass、HiZPass、GBufferPass、AoPass、LightingPass、TransparentPass、TonemapPass、UiPass
  ui/                  DebugUi 上下文/后端 + 按窗口拆分的 DebugUi{Scene,Inspector,Animation,Debug,Perf}.cpp
  core/                AppState.hpp、Log.hpp、MathUtil.hpp、GpuCommon.hpp
shaders/
  common/              bindings.glsl、pass_bindings.glsl、brdf_core.glsl、brdf.glsl、material.glsl、shadow.glsl、cubemap.glsl、cull_common.glsl
  passes/              cull_frustum.comp/cull_previous.comp/cull_occlusion.comp/hiz_downsample.comp、shadow/gbuffer/ao/lighting/forward/highlight/tonemap 与 bake_irradiance/prefilter/dfg + fullscreen.vert
examples/vintage_car/ 调用 vkr_renderer 渲染 vintage-car 的示例 exe（默认 extended 变体）
examples/veach_ajar/  渲染 veach-ajar（玻璃/发光材质 + PNG 纹理）的示例
examples/animated_cube/ 仓库内自制动画立方体（TRS 通道动画）
third_party/          vkwrap / SDL / cgltf / glm / libspng / zlib / imgui 子模块
```

## 实现要点

- **组合根与输入**：`Application` 拥有 `Window`、`GpuContext`、`ModelData`（shared）、
  `Scene`、`RenderScene`、`DebugUi`、`CameraController`、`AnimationPlayer`、`InputRouter`
  和设置结构体；`Renderer` 不再处理 SDL 事件、不构建 UI，只接收 `FrameInput`
  （视口尺寸、view/projection/eye、近远平面、时间、光照/渲染设置、选中节点、ImDrawData）。
- **资源生命周期**：`GpuContext` 创建一次；`FrameLoop` 持有 swapchain、`FrameSync` 与
  每槽位命令池/命令缓冲，resize 仅重建 swapchain 并保留 `FrameSync` 的 timeline 值。
  `Renderer` 每次 swapchain 重建时重建 `RenderTargets`，不调用 `vkDeviceWaitIdle`。
  换模/容量变化通过 `GpuContext::Deletion()`（`DeletionQueue`）按 timeline 延迟销毁旧
  实例/间接缓冲、旧 `RenderScene` 纹理 bindless 槽位与材质表区间；只有最终 Shutdown
  才会 `vkDeviceWaitIdle`。拖放换模先解析/上传新场景，成功后才切换 `Renderer::SetScene`，
  失败保留旧场景且不退出应用。
- **帧首/帧间同步**：`Renderer` 在每个帧命令缓冲开头插入上一帧到当前帧的 image barrier
  （depth/GBuffer/HDR/shadow/AO/Hi-Z）；各 pass 之间的 barrier 统一在 `Renderer::Record`
  系列函数里书写：Cull→Shadow（cull args/count buffer 的 compute write →
  `DRAW_INDIRECT` indirect read）、Shadow→采样、Phase1→Hi-Z compute depth read、
  Hi-Z→OcclusionCull、OcclusionCull→Phase2/Transparent、GBuffer→AO/Lighting、
  Lighting→Transparent（含 HDR COLOR_ATTACHMENT_READ 与 depth 读写）、
  Transparent→Tonemap、Tonemap→UI、UI→capture transfer、capture→present。
  `HiZPass` 内部在每个 mip dispatch 后对刚写入的 mip 插入 storage write→sampled read
  barrier。swapchain、HDR 与 cull/Hi-Z 路径均已通过 synchronization validation。
- **绑定模型**：三个 descriptor set：
  - Set 0 Frame（每槽位 3 个 UBO：Camera/Frame/Lighting，256 字节对齐子区段）；
  - Set 1 Pass（**push descriptors**，所有 pass 共用布局：binding 0-4 GBuffer RT0-3 +
    depth，5 级联阴影 `sampler2DArrayShadow`，6 HDR 采样，7 AO，8 为 occlusion cull
    使用的 Hi-Z 采样）；compute culling 使用自己的 pipeline layout（复用 Frame/Pass
    两个 set layout，compute push constant range 64 字节，不绑定 set 2）。
  - Set 2 Bindless（sampled 2D images[1024]、storage images[64]、storage buffers[64]、
    samplers[1024]、sampled cube images[64]，update-after-bind + partially-bound，槽位由
    带 generation 的 `SlotPool` 管理，槽位 0 为 dummy）。
  - 材质表是全局 host-visible SSBO（`MaterialTable`，4096 项 × 176 字节），通过
    buffer device address 写入 `FrameData.material_table`；`RenderScene` 持有按稳定
    object ID 索引的持久化 object buffer（每槽位 `InstanceData` + `CullItem`，双缓冲
    per-frame 写入）以及两份 ping-pong 可见性 buffer，同样通过 BDA 访问。每槽位的三套
    indirect args/count buffer（frustum/shadow、occlusion phase 2、previous-visible
    phase 1）与 stats 读回 buffer 由 `FrameResources` 按 scene 容量延迟回收重建；count/args
    通过 push constant 中的设备地址写入。不再有 set 3 或顶点实例属性。
  - `BindlessResources::Clear` 不再用于换模；槽位通过延迟 `Shutdown` 逐个注销。
- **渲染顺序**：`Cull (compute 视锥/阴影剔除) → Shadow (3 级联，逐级联列表) → [Hi-Z
  开启时: Phase1 (上一帧可见集合写 GBuffer+depth) → Hi-Z → OcclusionCull → Phase2 (补画
  新可见物体)] → GBuffer → AO → Lighting → Transparent + Highlight → Tonemap → UI →
  Capture → Present`。线框模式或关闭 Hi-Z occlusion 时单次 GBuffer 直接清写深度；
  transparent 始终使用同一 cull 集的 indirect count 绘制。
  - GBuffer 采用紧凑 20 B/px 布局，并在创建前查询格式支持（不支持时回退 16F）：
    RT0 `R8G8B8A8_SRGB`（base color rgb + 材质 AO）、RT1 `A2B10G10R10_UNORM`
    （八面体法线 xy + roughness + flags）、RT2 `R8G8B8A8_UNORM`（metallic、clearcoat、
    clearcoat roughness、标量 F0）、RT3 `B10G11R11_UFLOAT`（emissive）、D32 深度。
  - 单个 GBuffer pipeline 通过动态 `CULL_MODE`/`FRONT_FACE` 覆盖 opaque/double-sided/
    mirrored 批次（mirrored 为负行列式节点，周期性地按状态分批 multi-draw），wireframe
    为独立 polygon-line pipeline。glTF CCW 前向面在 Y 翻转投影下按
    `VK_FRONT_FACE_COUNTER_CLOCKWISE` 处理。
  - GPU 剔除（`CullPass`）：`DrawList` 不再做 CPU 视锥剔除，而是按稳定的
    object ID（节点 primitive 顺序，隐藏项带 inactive flag 保留槽位）上传 primitive
    级包围球/紧致 AABB。frustum compute 对相机与 3 个阴影级联分别做包围球测试，
    用原子计数器把 indirect 命令紧凑写入按 category 与逐级联阴影分区的共享
    args buffer；transparent 分类保留 CPU 远近排序位置，以固定 count + 每条命令
    `instanceCount=0/1` 保序剔除。所有几何/阴影/透明绘制改为
    `vkCmdDrawIndexedIndirectCount`，不再由 CPU 上传逐条命令。
  - 两阶段 Hi-Z 遮挡剔除：`cull_previous.comp` 先按上一帧可见性生成 phase 1 列表，
    GBuffer 第一遍绘制这些物体（写 depth + GBuffer）；`HiZPass` 用 compute 生成
    R32_SFLOAT 最大深度金字塔（mip0 1:1 拷贝 depth，后续每级取 2x2 及奇数边沿最大值，
    空像素 depth=1.0）。`cull_occlusion.comp` 把全部物体世界 AABB 投影为屏幕矩形与
    最近深度，仅当最近深度大于覆盖该矩形的所有 Hi-Z tile 最大深度（加 bias）时才
    保守剔除，并把本帧可见性写入 ping-pong 可见性 buffer；phase 2 GBuffer 只补画
    “本帧可见且上一帧不可见”的物体（load GBuffer/depth 后正常 depth test 写入）。
    透明物体也参与该测试。最终可见 draw/triangle 计数从 GPU count buffer 拷贝到
    host-visible stats buffer（transfer→host barrier），供 UI 在下一帧显示。
  - 透明物体按视空间深度从远到近绘制（`DrawList` 排序后 GPU 剔除阶段保留顺序写入
    independent 命令，`firstInstance` 保留全局项下标），透明/高亮在 HDR 上混合并按
    GBuffer 深度测试（不写深度）。
  - 阴影为 3 层级联方向光（`ShadowCascades` 按相机视锥/拟合包围盒分割并做 texel snapping，
    3 层 2048² D32 数组纹理，3×3 PCF）；阴影环境状态在 `LightingData`。
  - AO 为屏幕空间半球采样（深度 + GBuffer 法线，R8_UNORM 目标；近似 GTAO 的可关闭
    效果），与材质 occlusion 纹理（若 glTF 提供）共同作用。
  - 光照/透明共用 `shaders/common/brdf_core.glsl` / `brdf.glsl`：GGX + height-correlated
    Smith、漫反射乘 `1-F`、clearcoat 按 Fresnel 衰减底层、IBL split-sum + 多散射能量补偿。
  - IBL 环境在 `GpuContext::Init` 中由 `gpu/EnvironmentBaker` 烘焙一次：程序化 studio
    equirect → SH9 辐照度 cubemap（32²）+ GGX 预滤波 cubemap（128², 6 mip）+ DFG LUT
    （128²），全部注册到 bindless；环境光不再使用旧的半球常量。
  - Tonemap 对 UNORM swapchain 做 ACES + linear→sRGB 编码（debug 视图仅做 sRGB 编码）；
    清屏色在 CPU 侧 sRGB→linear 后传入，保证最终显示色一致。
- **场景分层**：`ModelData` 是不可变资产（顶点/索引、网格、节点模板、材质、纹理、动画）；
  `Scene` 是运行时实例（SoA 节点、TRS、可见性、世界矩阵脏缓存，`UpdateWorldMatrices`
  只重算脏子树；支持 `AppendInstance` 放置同一模型多份）；`RenderScene` 是 GPU 场景
  （合并顶点/索引缓冲、纹理 bindless 注册、全局材质表区间、稳定 object ID 的持久化
  object buffer），上传由 Application 完成，Renderer 只引用；`DrawList` 每帧从
  `Scene` + `RenderScene` 生成稳定 object ID 顺序的绘制项、分类/透明排序并上传实例
  与 primitive 级剔除元数据，实际可见性由 GPU compute 决定。
  动画播放采样写入 `Scene` 本地 TRS 并标记脏节点；Inspector 编辑同样只改内存并标脏。
- **场景导入**：`asset/GltfLoader` 用 cgltf + `MappedFile`（Win32/POSIX mmap）读取
  glTF/GLB/外部 buffer，`MappingPool` 维持映射存活；图像 `Image::encoded` 是映射视图；
  `TextureData::levels` 是 `owned_pixels` 或 libktx `storage` 的视图。PNG 经 libspng
  解码后 GPU 生成 mip；KTX2 保留原 VkFormat 与全部 mip、BasisU 转码；缺失纹理回退 dummy。
  材质支持 base/metalrough/normal/emissive/occlusion 贴图、alpha mask/blend、double-sided、
  clearcoat、specular/ior、emissive strength、unlit、传输近似为半透明。
- **上传**：单层 mip0 优先 `vkw::UploadImageDataHostCopy`（不可用时回退 staging），
  KTX2 多 mip staging 按 offset 直接写入、无 `concat`；顶点/索引走 `Uploader`；材质表
  通过映射内存直接写入并 flush；dummy/纹理在 `RenderScene` 注销时延迟回收。
- **UI 与交互**：`InputRouter` 把 SDL 事件转成相机/UI 动作（F1 切换 UI、C 切换轨道/FPS、
  WASD+QE、鼠标轨道/平移/注视/滚轮）；UI 窗口只改 `Scene`/设置结构体。`DebugUi::Init`
  后有一个 warm-up UI 帧，保证第一帧（包括 `--capture`）就能显示完整窗口。调试窗口
  提供 “Hi-Z occlusion cull” 开关；Perf 窗口新增 Cull 与 Hi-Z 计时，Debug 窗口显示
  GPU 统计的可见 draw calls/triangles。
- **多显示器 DPI**：`Window` 以 `SDL_WINDOW_HIGH_PIXEL_DENSITY` 创建；`DebugUi` 用
  `SDL_GetWindowDisplayScale` 与 `FontScaleDpi` 按帧同步，不调用 Win32 专有 DPI API。
- **跨平台约束**：渲染代码只依赖 SDL3 + volk + 标准 C++，不调用 Win32 API；路径同时接受
  `/` 和 `\`；着色器/UBO 使用显式布局（std140/430 + static_assert）；截图层仅桌面端
  （Android 不要传 `--screenshot`）。`vkwrap` 的 `Swapchain` 额外请求 `TRANSFER_SRC`
  usage 以支持 `--capture` 回读，并在能力不支持时自动省略。
- **ImGui 后端注意**：以 `IMGUI_IMPL_VULKAN_USE_VOLK` 编译（链接 `vkwrap_volk`），初始化前
  调用 `volkLoadInstance`/`volkLoadDevice`；后端使用动态渲染。`DebugUi` 的销毁由
  `Application::Shutdown` 在设备空闲后调用 `DebugUi::Shutdown(device)`。

## TODO（设计文档后续步骤）

以下按设计文档第 6/7/8/9 节的后续路线记录，当前均未实现或仅为近似实现：

- [ ] **点光源 / 聚光灯**：在 `LightingData`/场景层支持多光源，随后做 clustered lighting；
  当前只有方向光。
- [ ] **TAA / Bloom / 独立 Exposure**：按目标帧结构接入 TAA、Bloom 与独立曝光 pass；
  当前仅 ACES 曝光在 tonemap 中完成。
- [ ] **移动端优化**：Vulkan 1.4 dynamic rendering local read 合并 GBuffer/Lighting，
  允许 GBuffer 作为 transient attachment；提供关闭 AO 等邻域效果的开关，并在真机测带宽，
  必要时再评估 forward+。
- [ ] **独立 Sky pass**：将天空/背景从 lighting 的 `clear_color` 分支拆成独立 pass。
- [ ] **精确 GTAO**：当前 `AoPass` 为屏幕空间半球采样近似（深度 + GBuffer 法线），后续替换为
  完整 GTAO horizon 搜索，并保持可关闭。
- [ ] **环境烘焙迁移到 compute**：当前 `gpu/EnvironmentBaker` 用一次全屏渲染烘焙 SH9
  辐照度、GGX 预滤波与 DFG LUT；后续可改为 compute shader 预计算并缓存到磁盘。
- [ ] **`RenderScene` 增量更新**：object buffer/材质表按脏区间更新，避免每帧重建绘制列表；
  当前 `DrawList` 每帧从 `Scene` + `RenderScene` 生成实例数据和间接参数。
- [ ] **跨模型多模型场景**：支持加载多个不同 `ModelData` 并在同一 `Scene`/`RenderScene`
  中引用多个资产；当前 `Scene::AppendInstance` 仅支持同一模型多实例，动画映射也只针对
  已加载的单一 `ModelData`。
- [ ] **单光源之外的阴影/照明扩展**：CSM 目前是单方向光 3 级级联；引入多光源后需要
  为点光/聚光增加对应阴影方案。

## 验证与约定补充

- **验证方式**：`VK_LAYER_VALIDATE_SYNC=1`（或旧 `VK_LAYER_ENABLES=...`）打开
  synchronization validation 跑 smoke test；`--frames N --no-ui`、`--capture`、拖放/重载
  和 resize 路径都应在 validation 下无错误、退出无对象泄漏。
