# vk-renderer 项目说明（AGENTS.md）

本文档记录项目结构、依赖、构建方式、实现约定与注意事项，供开发与自动化代理参考。
面向用户的简介见 `README.md`。

## 项目定位

基于 `vkwrap`（Vulkan 1.4 薄封装）的 3D 渲染器 / 游戏引擎骨架：SDL3 窗口 +
swapchain + 深度附件动态渲染，cgltf 导入场景、PNG/KTX2 材质纹理、GLM 线性代数、
EnTT ECS 世界、Dear ImGui 编辑器调试 UI。渲染管线为 Deferred + Forward 透明 +
正式 IBL + 级联阴影 + 屏幕空间 AO + 独立 Sky/环境背景 + TAA + HDR Bloom + ACES/sRGB
tonemap，并带 compute 视锥剔除与两阶段 Hi-Z 遮挡剔除。

架构按游戏引擎模块拆分，每个模块一个静态库，依赖方向由 CMake 强制：

```
  games/sample      apps/viewer + editor
        \            /
            runtime                 主循环、模块装配
   /     /     |      \       \
  world       animation  input   (后续: physics/audio/script)
   |
  render ── asset
   |         |
  gpu      platform
     \      /
       core
```

- `vkr_core`：`Log`、`MathUtil`、`Handle`（带 generation 的句柄表）、`RangeAllocator`
  （对齐区间分配/释放/合并，高水位增长不移动存活区间）、`DeletionQueue`（按 timeline
  延迟销毁，不依赖 Vulkan）、`Stats`（`FrameStats` / `PassTimings`）。
- `vkr_platform`：`App`/`CreateApp` 抽象应用接口与 `SdlEntry.cpp`（唯一
  `SDL_MAIN_USE_CALLBACKS` 入口，负责 `SDL_Init(SDL_INIT_VIDEO)` 和四个 SDL 回调转发；
  CMake 的 `vkr_add_app` 把该入口 TU 一并编入应用可执行文件）、`Window`（SDL 窗口与
  像素尺寸/DPI）、`FileMapping`。
- `vkr_asset`：`AssetId`（稳定 ID，模型路径哈希 + 子资产派生）、`AssetRegistry`
  （同步/工作线程异步加载、状态 Loading/Ready/Failed、纹理解码缓存）、`ModelData`
  （按 mesh 持有顶点/索引，GPU 上传交接后释放 CPU 几何和解码纹理）、`GltfLoader`
  （含 `KHR_lights_punctual` 光源模板）、`TextureLoader`、`EnvironmentBaker`（程序化环境
  与 SH9，纯 CPU）。不依赖 Vulkan 对象/GPU 库。
- `vkr_gpu`：`GpuContext`（实例/设备/表面/分配器/上传器 + 全局 bindless 与材质表 +
  IBL 预计算 + 删除队列）、`GpuProfiler`（基于 `vkw::TimestampQueryPool` 统计
  `PassTimings`）、`EnvironmentBaker`（GPU 烘焙）、`MaterialTable`（全局 BDA 材质表）、
  `Screenshot`（截图层配置）、`GpuCommon`（渲染格式常量与 `vkw::HostBufferDesc` 使用）；
  `core/DeletionQueue.hpp` 按 timeline 延迟销毁；`FrameLoop`、
  `BindlessResources`/`SlotPool`、`TimestampQueryPool`、
  `DescriptorSetLayoutBuilder`/`DescriptorWriter`、命令缓冲/indirect count/fill buffer、
  `Device::WaitIdle/FormatProperties/Features` 等通用 Vulkan 设施已收敛到
  `third_party/vkwrap`，`vkr_gpu` 只保留类型 alias 与引擎语义封装。
- `vkr_render`：只依赖 `gpu` / `asset` 数据类型 / `core`，**不依赖 SDL、world、编辑器**：
  - `RenderWorld`：渲染器侧场景，提供 `CreateMesh` / `CreateMaterial` /
    `CreateTexture` / `AddInstance` / `Remove` / `AddLight` 等句柄 API；内部维护共享
    vertex/index arena（区间分配、按预算帧内上传、扩容用 GPU copy）、逐纹理 bindless
    槽位与共享 sampler 缓存、**材质类型注册表 `MaterialRegistry`**（内置 PBR 为第一个
    类型，256 字节固定参数槽，`BuiltinMaterials` 提供内置 SPIR-V 与参数元数据）、
    逐材质表项、稳定 object slot 的持久化 object buffer（`InstanceData` +
    `CullItem` 双缓冲，`InstanceData::custom` 显式逐物体参数）与 ping-pong 可见性 buffer。
  - `Material` / `MaterialRegistry`：`ShadingPath`（Deferred/Forward）、`BlendMode`、
    `PassKind`（GBuffer/Shadow/Forward）、`MaterialTypeDesc`（SPIR-V variants、参数
    布局/编辑元数据、形变/阴影变体声明）；`vkr_add_material` CMake helper 从只写
    `EvaluateSurface` 钩子的材质 GLSL 生成各 pass 包装入口并嵌入 SPIR-V（模板位于
    `shaders/include/vkr/`）。
  - `DrawList`：动态绘制桶取代固定 `DrawCategory`；桶键为解析后的 per-pass pipeline
    配置（材质类型、blend、cull/front），`CullItem` 按 pass 保存桶号，`FrameResources`
    的 GPU 桶表按 pass region 前缀和布局；透明物体按深度排序后把相邻同 pipeline 合为
    固定槽段（最坏退化为逐物体 draw）。
  - `FrameGraph`：每帧按 pass 声明的 `ResourceUse`（stage/access/layout）对图像/buffer
    自动推导 barrier，维护跨帧资源状态并支持条件 pass 的动态输入与 ping-pong 历史；
    暂不涉及资源别名/pass 重排/异步计算，swapchain overlay/capture 等外部同步仍在
    `Renderer` 显式处理。
  - `Renderer`：只接收 `FrameInput`（`RenderView`、extent、时间、`RenderProfile`、
    通用 `RenderOverlay*`、outline 的 `InstanceHandle` 列表）并接收 `RenderWorld&`；
    不持有 `Scene`/ECS，不构建 UI。`RenderProfile` 拆为 `QualitySettings` /
    `EnvironmentProfile` / `DebugSettings`（旧名 `RenderSettings` 保留为 alias）。
  - `RenderView`/`RenderTypes`：view/projection/eye/near/far 与 `RenderProfile`
    （画质/环境/调试三级配置）、`RenderTargetHandle` 等渲染接口类型。
  - `Overlay`：`RenderOverlay` 抽象接口（editor 的 `ImGuiOverlay` 实现它）。
  - `RenderTargets`（含 Hi-Z mip 链、5 级 Bloom 降采样链与两份 TAA history ping-pong 目标）、
    `FrameResources`、`DrawList`、`PassLayouts`、`ShadowCascades`、`Capture`、`Taa`（Halton
    jitter/投影偏移辅助），`passes/` 下普通类 pass（无虚基类）与内部头。
  - 渲染子 pass 使用 `RenderWorld` 的单一共享 vertex/index arena；mesh 增删通过
    `RangeAllocator` 增量分配区间，顶点/索引保持 mesh 内相对值，`CullItem.vertex_offset`
    与 indirect 命令传递偏移；`Renderer` 在帧命令缓冲开头调用
    `RenderWorld::RecordUploads`，按每帧 6 MiB 预算从每槽位 staging buffer 分批上传，
    `DrawList` 在 `RecordUploads` 之后构建，上传完成前实例在 `DrawList` 中保持 inactive。
- `vkr_world`：EnTT ECS 世界与渲染桥：
  - `Components.hpp`：`StableId`、`Name`、`LocalTransform`、`WorldTransform`、
    `Parent`/`Children`、`Visibility`、`DirtyTransform`、`MeshRenderer`
    （`AssetId mesh` + 可选 `AssetId material` 覆盖）、`RenderProxy`
    （运行时 `InstanceHandle`，不存盘）、`PrefabRoot`/`PrefabNode`、
    `CameraComponent`、`DirectionalLight`、`PointLight`、`SpotLight`。
  - `World`：实体创建/销毁、glTF prefab 实例化（根实体 + 节点实体树 + 动画节点映射）、
    pose 重置、可见性继承、世界包围盒；`entt::entity` 只在运行时使用，存档用 `StableId`。
  - `TransformSystem`：只处理带 `DirtyTransform` 的子树，按深度排序父先子后更新。
    `World::SetParent` 会沿祖先链检查并拒绝成环。
  - `RenderSync`：world → render 的唯一通道；按资产懒创建纹理/材质/mesh，为
    `MeshRenderer` 实体创建/更新/销毁 `RenderWorld` 实例和 `RenderProxy`，同步方向光、
    点光源与聚光灯（位置/朝向取自实体 `WorldTransform`），采集选中子树 outline 句柄，
    模型资产卸载后经时间线延迟释放 GPU 资源。
  - `Serialization`：基于 Glaze 的版本化 JSON 场景格式 `.vkrscene`（version 3）；
    `SceneFormat.hpp` 的 DTO 同时供序列化与 JSON Schema 生成使用（`SceneSchema.cpp` /
    `schemas/vkrscene.schema.json`）。运行时严格校验：未知字段、缺失字段、版本不匹配、
    数组长度和数值/锥角约束都会拒绝，加载失败不会修改世界（先全部加载资产再实例化）。
- `vkr_animation`：`AnimationSystem` 驱动 `PrefabRoot` 的节点实体（glTF 动画通道按节点
  索引映射到实体），采样写入 `LocalTransform` 并标脏；暂停且时间/片段未变化时不再采样，
  保留手动编辑。
- `vkr_input`：`InputState` / `InputRouter`，把 SDL 事件映射为 gameplay `Action`
  （WASD/QE/Shift/C/F1）与指针状态；不依赖编辑器；`ConsumeForStep` 保证按下/释放
  边沿只被固定步消费一次。
- `vkr_runtime`：`Engine`（组合根：Window/GpuContext/AssetRegistry/World/
  RenderWorld/Renderer/AnimationSystem/TransformSystem/RenderSync；固定步长累加器 +
  可变帧率渲染；`BeginFrame` → `SyncScene` → `Render`）、`CameraController`/
  `CameraState`（轨道/FPS 相机；每帧把位姿写入相机实体的 `LocalTransform` +
  `CameraComponent`，`BuildRenderView` 从相机组件生成 `RenderView`）。
- `vkr_editor`：`DebugUi*`（Scene 层级树/Inspector/Animation/Debug/Perf 窗口，
  直接编辑 ECS 组件与设置；资产列表带 unload 按钮）与 `ImGuiOverlay`
  （实现 `render::RenderOverlay`，动态渲染 ImGui draw data）。游戏目标不链接此库。
- `vkr_viewer` + `vk_renderer`：查看器/编辑器组合根 `Application`（实现
  `platform::App`：Engine + editor + InputRouter + CameraController）和 `Options`；
  `apps/viewer/Main.cpp` 只提供 `vkr::platform::CreateApp` 工厂。
- `games/sample`：只链接 engine 模块（不含 editor）的最小示例游戏，演示 EnTT prefab、
  固定步 gameplay system 和渲染；同样通过 `vkr::platform::CreateApp` 接入平台入口。
- `assets/animated_cube/`：仓库自带的示例模型（供查看器和测试使用）；`cmake/SceneAssets.cmake`
  在 configure 时下载固定提交的 vintage-car / veach-ajar 示例资源到 `build/assets/`，
  统一用 `vk_renderer --model <path>` 打开，不再为不同模型生成独立可执行文件。
- `assets/feature_test/` + `tools/feature_scene/`：引擎特性测试 GLB（全自包含、PNG 贴图、
  内嵌相机与 `KHR_lights_punctual` 光源）：`materials` / `geometry` / `lighting` /
  `shadows_post` / `animation`，由 `generate.py`（Blender 无头）生成，`validate.py` 做结构
  校验，`capture.ps1` 批量截图；测试矩阵见 `assets/feature_test/README.md`。

`apps/viewer/Main.cpp` 和 `games/sample/main.cpp` 只负责实现 `platform::App` 并定义
`vkr::platform::CreateApp`；`SDL_MAIN_USE_CALLBACKS`、`SDL_Init(SDL_INIT_VIDEO)` 及四个
SDL 回调集中在 `engine/platform/src/SdlEntry.cpp`，由 CMake `vkr_add_app()` 加入应用
可执行文件；查看器通过 `--model`/`--scene` 等命令行参数选择场景，不再为单个模型建独立 target。

## Submodule

依赖均从 GitHub 上游拉取并固定在具体提交：

| 路径 | 上游 | 版本 |
| --- | --- | --- |
| `third_party/vkwrap` | `https://github.com/LEAVING-7/vkwrap.git` | `47650f0`（main） |
| `third_party/SDL` | `https://github.com/libsdl-org/SDL.git` | `release-3.4.22`（`4efb4a0`） |
| `third_party/cgltf` | `https://github.com/jkuhlmann/cgltf.git` | `85cd623` |
| `third_party/glm` | `https://github.com/g-truc/glm.git` | `6f14f47`（GLM 1.0 系） |
| `third_party/libspng` | `https://github.com/randy408/libspng.git` | `8dc9b96` |
| `third_party/zlib` | `https://github.com/madler/zlib.git` | `3a4e515` |
| `third_party/imgui` | `https://github.com/ocornut/imgui.git` | `db0f247`（1.93.2 WIP） |
| `third_party/entt` | `https://github.com/skypjack/entt.git` | `v3.15.0`（`d4014c7`） |
| `third_party/glaze` | `https://github.com/stephenberry/glaze.git` | `v9.1.0`（`43b175e`） |
| `third_party/doctest` | `https://github.com/doctest/doctest.git` | `v2.5.3`（`2d0a935`） |

KTX 不使用子模块：通过 `find_package(KTX)` 使用本机安装的 KTX-Software
CMake 包（默认提示路径 `D:/MyPrograms/KTX-Software`，可用 `KTX_DIR` 缓存变量
或 `KTX_SDK` 环境变量覆盖），运行时把 `ktx.dll` 复制到可执行文件旁。

首次 clone 未递归时执行：

```powershell
git submodule update --init --recursive
```

zlib 与 libspng 是静态自建目标（`ZLIB::ZLIBSTATIC` + 手动 `spng` 目标，
不用 libspng 自带 CMake 的系统 ZLIB `find_package`）；glm/cgltf/entt/glaze/doctest 为
INTERFACE 目标，imgui 为静态目标，在 CMake 中定义。

## 依赖与工具链

- Vulkan SDK 1.4（`VULKAN_SDK` 环境变量，提供头文件、Volk、VMA、SPIRV-Reflect 与
  `glslangValidator`）
- 本机 KTX-Software（提供 `KTX::ktx` 共享库与 `ktx.dll`，见上）
- CMake ≥ 3.31、Ninja、`clang++`（MSVC ABI，C++23）或 MinGW `gcc`/`g++`
- SDL3 通过官方 CMake 按子系统裁剪：`SDL_SHARED=OFF`、`SDL_STATIC=ON`，关闭
  audio / gpu / render / camera / joystick / haptic / hidapi / power / sensor / dialog /
  tray / opengl / opengles，以及 `SDL_DUMMYVIDEO` / `SDL_OFFSCREEN`，只保留 video
  （仅 Windows 驱动）+ Vulkan（以及 events/timer 等基础模块），链接 `SDL3::SDL3` 静态库。
- `vkwrap_embed_spirv` 通过 `glslangValidator --depfile` + CMake `DEPFILE` 跟踪
  `shaders/common/*.glsl` 等 include 依赖，修改公共 GLSL 会触发相关 shader 重编。
  GPU 模块嵌入 bake shader，render 模块嵌入场景渲染 shader。

## 构建与运行

```powershell
cmake --preset win-clang-debug
cmake --build build/win-clang-debug

# 自带示例模型（configure 仍会下载/校验 vintage-car 与 veach-ajar 到 build/assets/）
.\build\win-clang-debug\vk_renderer.exe --model assets/animated_cube/cube.gltf
.\build\win-clang-debug\vk_renderer.exe --model build/assets/vintage-car/vintage_car_extended.gltf --turntable
.\build\win-clang-debug\vk_renderer.exe --model build/assets/veach-ajar/veach_ajar_core.gltf

# 通用查看器/编辑器加载任意 .gltf/.glb，或加载引擎场景文件
.\build\win-clang-debug\vk_renderer.exe --model <scene.gltf>
.\build\win-clang-debug\vk_renderer.exe --scene <level.vkrscene>

# 同屏加载多个模型并单独卸载（查看器 Scene 窗口资产列表 unload 按钮）
.\build\win-clang-debug\vk_renderer.exe --model a.gltf --add-model b.gltf

# 渲染 N 帧后退出（常与 --no-ui / 截图组合做冒烟验证）
.\build\win-clang-debug\vk_renderer.exe --model <scene.gltf> --frames 60 --no-ui

# 最小示例游戏（不链接 editor）
.\build\win-clang-debug\games\sample\sample_game.exe --frames 60

# 单元测试（World/Transform/序列化/DrawList/ShadowCascades/slot 复用，纯 CPU）
ctest --test-dir build/win-clang-debug --output-on-failure

# 修改 SceneFormat.hpp 后重新生成并更新入库的 JSON Schema
.\build\win-clang-debug\tools\scene_schema\vkr_scene_schema.exe schemas\vkrscene.schema.json

# 使用 Vulkan SDK 的 VK_LAYER_LUNARG_screenshot 抓帧（输出 <dir>/<frame>.ppm）
.\build\win-clang-debug\vk_renderer.exe --model <scene.gltf> --frames 3 `
  --screenshot 0 --screenshot-dir shots

# Release 构建
cmake --preset win-clang-release
cmake --build build/win-clang-release

# MinGW 构建（gcc/g++ + Ninja；运行时需让 libgcc/libstdc++/libwinpthread 在 PATH 中）
cmake --preset win-mingw-debug
cmake --build --preset win-mingw-debug
cmake --preset win-mingw-release
cmake --build --preset win-mingw-release
```

### 命令行参数

- `--model <path>`：要加载的 glTF/GLB 路径（查看器必填；示例预置默认场景，
  显式参数可覆盖）。
- `--scene <path>`：加载 `.vkrscene` JSON 场景文件（prefab + 方向光/点光/聚光），可替代
  `--model`。
- `--save-scene <path>`：初始化完成后把当前 world 写出为 `.vkrscene`。
- `--add-model <path>`：额外实例化一个模型到同一 world（可重复）。
- `--frames <N>`：提交并呈现 N 帧后正常退出；缺省或 `0` 表示持续运行到窗口关闭或按 ESC。
- `--no-ui`：隐藏 ImGui 调试界面（F1 也可切换）。
- `--fps`：启动时即切入 FPS 自由飞行相机（运行时也可用调试窗口单选或 `C` 键切换）。
- `--debug-view <0-6>`：初始调试显示模式（0 光照 PBR / 1 基色 / 2 世界法线 / 3 金属度 /
  4 粗糙度 / 5 世界空间棋盘格 / 6 三级阴影贴图分栏），也可在调试窗口切换。
- `--turntable`：启动即开启轨道模式自动旋转（转盘展示）。
- `--no-shadows`：禁用方向光级联阴影（默认开启，调试窗口也可切换）。
- `--no-taa`：禁用 TAA（默认开启，调试窗口也可切换）。
- `--no-clustered-lights`：禁用局部光源 Cluster 分配，退回全量遍历的参考路径（默认开启 Cluster，调试窗口也可切换）。
- `--occlusion`：启动时开启两阶段 Hi-Z 遮挡剔除（默认关闭，调试窗口也可切换）。
- `--anim-time <sec>`：启动时把首个动画定位到指定时间（静态姿势验证用）。
- `--capture`：等所有 pending mesh 上传完成（`RenderWorld::HasPendingMeshUploads()`
  为 false）后回读交换链写出 `screenshot_ui_<n>.ppm`（调试窗口按钮同功能），避免预算
  上传期间截到半成品场景。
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
CMakeLists.txt        顶层构建：模块静态库依赖图 + viewer/sample 目标
CMakePresets.json     win-clang-{debug,release} / win-mingw-{debug,release}
cmake/
  ThirdParty.cmake    子模块与第三方目标（vkwrap/SDL/ImGui/EnTT/zlib/spng/KTX 等）
  SceneAssets.cmake   固定提交的示例场景下载与 SHA256 校验（供 viewer --model 使用）
  VkrHelpers.cmake    DLL 复制、vkr_add_app（共享 SDL 入口）与 vkr_embed_spirv
engine/
  CMakeLists.txt  按依赖顺序 add_subdirectory 各引擎模块；各模块目录自带 CMakeLists.txt
  core/       include/core/{Log,MathUtil,Handle,Stats,Grow,RangeAllocator,DeletionQueue}.hpp,
              src/{Log,DeletionQueue}.cpp
  platform/   include/platform/{App,Window,FileMapping}.hpp, src/SdlEntry.cpp 等
  gpu/        GpuContext/GpuProfiler/EnvironmentBaker/MaterialTable/Screenshot/GpuCommon
              （FrameLoop/BindlessResources 头文件为 vkwrap 类型 alias）
  asset/      AssetId/AssetRegistry/ModelData/GltfLoader/TextureLoader/EnvironmentBaker
  render/     RenderWorld/Renderer/RenderView(RenderTypes)/RenderProfile/Overlay/RenderTargets/
              FrameResources/FrameGraph/DrawList/Material+MaterialRegistry/BuiltinMaterials/
              PassLayouts/ShadowCascades/Capture/ShaderLayout/Taa/LightClusters
              include/render/passes/ 与 src/passes/ 各渲染 pass（Cull/Shadow/HiZ/GBuffer/
              Ao/LightCluster/Lighting/Sky/Transparent/Taa/Bloom/Tonemap）
  world/      Components/World/Transform/TransformSystem/RenderSync/Serialization/
              SceneFormat/SceneSchema
  animation/  AnimationSystem
  input/      Input (InputState/InputRouter/Action)
  runtime/    Engine/CameraController
editor/       include/editor/{DebugUi,ImGuiOverlay}.hpp, src/DebugUi*.cpp + ImGuiOverlay.cpp
apps/viewer/  Application.*（组合根）、Options.*、Main.cpp（CreateApp 工厂）
games/sample/ 最小示例游戏（不链接 editor）
tools/scene_schema/ 生成 .vkrscene JSON Schema 的小工具（vkr_scene_schema）
tools/feature_scene/ 特性测试 GLB 生成器（generate.py）、结构校验（validate.py）与批量截图（capture.ps1）
schemas/      vkrscene.schema.json（入库的 JSON Schema，测试校验与生成结果一致）
assets/       animated_cube 示例模型（cube.gltf / cube.bin）；feature_test/ 特性测试 GLB 与参考截图
shaders/
  common/     bindings.glsl、pass_bindings.glsl、brdf_core.glsl、brdf.glsl、lighting.glsl、
              material.glsl、shadow.glsl、cubemap.glsl、cull_common.glsl、cluster.glsl
  include/vkr/ surface.glsl 与 vertex/shadow/gbuffer/forward 材质 pass 模板
  passes/     cull_frustum.comp/cull_previous.comp/cull_occlusion.comp/hiz_downsample.comp、
              cluster_build.comp、shadow(含 shadow_depth.frag 默认深度阴影)/gbuffer/ao/
              lighting/sky/forward/highlight/taa/bloom/tonemap 与 bake_irradiance/prefilter/dfg
              + fullscreen.vert
third_party/  vkwrap / SDL / cgltf / glm / libspng / zlib / imgui / entt / glaze / doctest 子模块
tests/       纯 CPU 单元测试（CTest + doctest，vkr_tests 目标）
```

## 实现要点

- **vkwrap 通用设施**：`vkw::FrameLoop`（swapchain + FrameSync + 每槽位命令缓冲）、
  `vkw::BindlessResources`（五类 bindless 数组 + 代际句柄，底层 `vkw::SlotPool`）、
  `vkw::TimestampQueryPool`、
  `vkw::HostBufferDesc`、`vkw::Allocator::CanUploadHostCopy`、
  `vkw::DescriptorSetLayoutBuilder`/`vkw::DescriptorWriter`（push descriptor / set update）、
  `vkw::CmdReset/Begin/EndCommandBuffer`、`CmdDrawIndexedIndirectCount`、`CmdFillBuffer`、
  `vkw::Device::WaitIdle/FormatProperties/SupportsFormatFeatures/Features` 及
  `vkw::FrameSync::CompletedValue`/`vkw::Uploader::CompletedValue` 均位于 vkwrap 子模块，
  渲染器与引擎各模块直接复用，不再保留本地 Vulkan 实现。
- **模块依赖与组合根**：`Renderer` 只认 `RenderWorld` 和 `RenderView`/`FrameInput`，
  不再持有场景指针、不依赖 SDL/ImGui/world。`runtime::Engine` 持有窗口/GPU/资产/ECS
  世界/渲染世界/渲染器/动画/TransformSystem/RenderSync，实现固定步长模拟（`fixed_step_`
  累加器 + `AddFixedUpdate` 回调）与可变帧率渲染分离；`apps/viewer::Application` 只做
  编辑器组合（Engine + DebugUi/ImGuiOverlay/InputRouter/CameraController/Options）。
- **主循环**：`Engine::BeginFrame(dt)` 轮询异步资产加载结果、按固定步长执行 gameplay
  回调、推进动画时间与累加器；调用方更新相机并 `SyncToWorld`；`Engine::SyncScene()`
  运行 `TransformSystem::Propagate`（只传播脏子树）与 `RenderSync::Run`；
  `Engine::Render(view, overlay, outlines)` 提交 `FrameInput` 给 Renderer。
- **渲染边界**：`RenderWorld` 提供 `CreateTexture` / `CreateMaterial` / `CreateMesh` /
  `AddInstance` / `SetTransform` / `SetVisible` / `Remove` / `AddLight` 等句柄 API，
  句柄统一 `{index, generation}`（`core/Handle.hpp`）。ECS `RenderProxy` 只存
  `InstanceHandle`，不存盘也不暴露给 render 模块。选中高亮改为 `InstanceHandle` 列表，
  overlay 改为 `RenderOverlay` 抽象接口（editor 的 `ImGuiOverlay` 实现），Renderer
  不再包含 ImGui 或选中节点逻辑。
- **资产系统**：`AssetRegistry` 用路径 canonical hash 生成稳定 `AssetId`，模型子资产
  （mesh/material/texture）由 `AssetId + AssetKind + index` 派生；`LoadModel` 同步
  加载，`RequestLoad` 在 worker 线程解析 glTF 并解码纹理到 `ModelData::decoded_textures`，
  主线程 `Poll()` 发布就绪状态。`Unload` 只释放 CPU 数据；`Engine::UnloadModel` 先销毁
  该资产的 prefab 实体，再让 `RenderSync` 通过删除队列延迟释放 GPU 纹理/bindless 槽/
  材质表项/网格，实现按资产卸载与多模型同屏。
- **资产格式**：`ModelData` 加载后在资产层共享，每个 `Mesh` 自带顶点/索引（图元 first_vertex/
  first_index 相对本 mesh 数组）；`RenderSync` 把 mesh 几何交给 `RenderWorld` 后
  `AssetRegistry::TakeMeshGeometry` 清空 `ModelData` 中的 CPU 副本，纹理上传后
  `ReleaseDecodedTextures` 释放解码像素与图像编码/mmap 存储。glTF 图像
  `Image::encoded` 是 mmap 视图，`TextureData::levels` 是 `owned_pixels` 或 libktx
  `storage` 的视图。材质支持 base/metalrough/normal/emissive/occlusion 贴图、alpha
  mask/blend、double-sided、clearcoat、specular/ior、emissive strength、unlit、传输
  近似为半透明。glTF `KHR_lights_punctual` 三种光源解析到 `ModelData::lights`
  （`LightTemplate`，节点 `light` 索引引用），spot 角度弧度转度，缺省 `range` 回退
  `kDefaultLocalLightRangeMeters = 20 m`。
- **世界与 prefab**：`World::InstantiatePrefab` 为 glTF 的每个节点创建实体（含
  `PrefabNode` 初始 TRS 与节点映射，挂在 prefab 根实体下），带 mesh 的节点添加
  `MeshRenderer`，glTF 相机节点添加 `CameraComponent`，光源节点添加
  `DirectionalLight` / `PointLight` / `SpotLight`（方向光从节点世界 `+Z` 换算方位/仰角，
  仅实例化时一次；点光/聚光用实体变换定位/定向，聚光沿 `-Z`；方向光 glTF color 暂不导入）。
  Prefab 自带光源由 `PrefabNode` 识别，`SaveWorldScene` 跳过它们以免重载重复。
  `World::MarkTransformDirty` 递归标记子树，`TransformSystem` 按深度更新。
  `RenderSync` 每帧遍历 `MeshRenderer + WorldTransform`，懒创建该模型 GPU 资源、按 mesh
  句柄创建 `RenderWorld` 实例并推送 transform/可见性/材质覆盖；模型卸载后无引用时释放
  纹理/材质/网格。资产序列化为 `.vkrscene` JSON（Glaze，带版本号），格式由
  `schemas/vkrscene.schema.json` 描述并从同一 DTO 自动生成。
- **资源生命周期**：`GpuContext` 创建一次；`FrameLoop` 持有 swapchain、`FrameSync` 与
  每槽位命令池/命令缓冲，resize 仅重建 swapchain 并保留 `FrameSync` 的 timeline 值。
  `Renderer` 每次 swapchain 重建时重建 `RenderTargets`，不调用 `vkDeviceWaitIdle`。
  旧对象/间接缓冲、旧 `RenderWorld` 网格 arena buffer、卸载的纹理 bindless 槽位与材质
  表项通过 `GpuContext::Deletion()` 按 timeline 延迟销毁；`RenderWorld` 实例移除时
  object slot 先进入待回收队列，等提交 timeline 完成后才复用并清零可见性 buffer。
  对象 buffer 与 FrameResources 间接绘制 buffer 容量按 2 的幂倍增
  （`core/Grow.hpp::GrowCapacity`，最小 64）。只有最终 Shutdown 才会 `vkDeviceWaitIdle`。
- **材质与绘制桶**：材质表每槽固定 256 字节（PBR 占前 176 字节），shader 用
  `MaterialBuffer(addr + index*256)` 解释；材质类型注册后 `CreateMaterial(type, params)`
  写入原始参数块，PBR `CreateMaterial(MaterialDesc)` 保留为内置类型参数构造。PBR 使用
  `shaders/passes/gbuffer.*` 等仓库 shader；自定义材质通过 `vkr_add_material` 只写
  `EvaluateSurface`，由 `shaders/include/vkr/` 模板生成各 pass 入口（示例见
  `games/sample/shaders/dissolve.glsl`）。`InstanceData::custom` 提供逐物体 vec4 参数
  （`InstanceDesc::custom` / `RenderWorld::SetCustom`）。阴影默认使用无采样 depth-only
  pipeline，masked/deform/custom-shadow 材质按类型懒创建专属阴影 pipeline；`shadow.frag`
  对 alpha mask 材质做 base color 采样 discard。
- **动态桶与剔除**：`DrawList` 每帧按材质类型/blend/cull/mirrored 生成 GBuffer、Forward
  （透明段固定槽）和 Shadow 桶，CPU 前缀和算出各桶 arg/count 区间并上传 GPU 桶表；
  `cull_*.comp` 仅按 `CullItem` 的 per-pass 桶号查表写 indirect args/counts，不感知类别；
  三套 indirect 集合（Cull/Previous/Occlusion）共用同一桶表布局，阴影三次级联按固定
  stride 分区，统计计数器位于桶计数之后并只拷贝 16 项到 stats buffer。
- **FrameGraph 与同步**：`Renderer` 每帧按启用的 pass 动态构建 `FrameGraph::Pass` 列表
  （条件 TAA/Bloom/Sky、debug view 6 强制阴影、TAA history ping-pong 等），`FrameGraph`
  维护跨帧资源依赖状态并按 `ResourceUse` 逐资源发 image/buffer barrier（布局全 GENERAL）；
  swapchain acquire/present/overlay/capture 仍作为外部资源由 Renderer 显式同步；
  cull buffer、cluster buffer 等 pass 内部/BDA 同步仍在各自 pass 内完成。
- **帧首/帧间同步**：`Renderer` 在帧首插入 swapchain/外部转换；`FrameGraph` 自动生成
  深度/GBuffer/HDR/shadow/AO/Bloom/TAA history/Hi-Z 等跨帧与 pass 间依赖（包括
  occlusion phase1→Hi-Z→cull→phase2、Lighting/Sky→Transparent、TAA→Bloom/Tonemap）；
  cull args/count 的 compute write→draw indirect 屏障由 `CullPass` 内部负责。
- **绑定模型**：三个 descriptor set：
  - Set 0 Frame（每槽位 3 个 UBO：Camera/Frame/Lighting，256 字节对齐子区段）；
  - Set 1 Pass（**push descriptors**，所有 pass 共用布局：binding 0-4 GBuffer RT0-3 +
    depth，5 级联阴影 `sampler2DArrayShadow`，6 HDR 采样，7 AO，8 为 occlusion cull
    使用的 Hi-Z 采样，9 为 Bloom/Tonemap 的 `sampler2D` 采样，10 为 TAA history 的
    `sampler2D` 采样，11 为阴影级联调试视图的 `texture2DArray` 采样）；compute culling 使用自己的 pipeline layout（复用 Frame/Pass
    两个 set layout，compute push constant range 64 字节，不绑定 set 2）。
  - Set 2 Bindless（sampled 2D images[1024]、storage images[64]、storage buffers[64]、
    samplers[1024]、sampled cube images[64]，update-after-bind + partially-bound，槽位由
    带 generation 的 `SlotPool` 管理，槽位 0 为 dummy）。
  - 材质表是全局 host-visible SSBO（`MaterialTable`，4096 项 × 256 字节固定参数槽；
    内置 PBR 参数块占前 176 字节，shader 以 `addr + index * 256` 解释），通过
    buffer device address 写入 `FrameData.material_table`；`FrameData` 另含
    `post_params`（sky/bloom 参数）、`prev_view_proj`（上一帧未 jitter 的 view-projection）
    与 `taa_params`（history 有效标志、当前帧混合权重、当前 NDC jitter 补偿）；
    局部光源使用每帧槽位双缓冲
    host-visible SSBO（最多 256 个 `GpuLightData` × 64 字节），每帧 `UploadLights(slot)`
    打包点光/聚光并在 `FrameData.light_table`/`light_count` 中传递；每槽位还有一份设备本地
    clustered light grid buffer（固定容量 32768 cluster × 33 word，通过 BDA 写入
    `FrameData.cluster_data`，网格参数在 `cluster_params`）；方向光单独保留在
    `LightingData` 中供 CSM 使用。`RenderWorld` 持有按稳定
    object ID 索引的持久化 object buffer（每槽位 `InstanceData` + `CullItem`，双缓冲
    per-frame 写入）以及两份 ping-pong 可见性 buffer，同样通过 BDA 访问。每槽位的三套
    indirect args/count buffer（frustum/shadow、occlusion phase 2、previous-visible
    phase 1）与 stats 读回 buffer 由 `FrameResources` 按容量延迟回收重建；count/args
    通过 push constant 中的设备地址写入。不再有 set 3 或顶点实例属性。
- **渲染顺序**：`LightCluster (compute 局部光源聚簇网格) → Cull (compute 视锥/阴影剔除) →
  Shadow (3 级联，逐级联列表) → [Hi-Z
  开启时: Phase1 (上一帧可见集合写 GBuffer+depth) → Hi-Z → OcclusionCull → Phase2 (补画
  新可见物体)] → GBuffer → AO → Lighting → Sky → Transparent + Highlight → TAA → Bloom →
  Tonemap → Overlay → Capture → Present`。线框模式或关闭 Hi-Z occlusion 时单次 GBuffer 直接清写深度；
  transparent 始终使用同一 cull 集的 indirect count 绘制。
  - GBuffer 采用紧凑 20 B/px 布局，并在创建前查询格式支持（不支持时回退 16F）：
    RT0 `R8G8B8A8_SRGB`（base color rgb + 材质 AO）、RT1 `A2B10G10R10_UNORM`
    （八面体法线 xy + roughness + flags）、RT2 `R8G8B8A8_UNORM`（metallic、clearcoat、
    clearcoat roughness、标量 F0）、RT3 `B10G11R11_UFLOAT`（emissive）、D32 深度。
  - GBuffer pipeline 按材质类型懒创建并通过动态 `CULL_MODE`/`FRONT_FACE` 覆盖
    opaque/double-sided/mirrored 批次，wireframe 在录制时替换 polygon-line pipeline。
    glTF CCW 前向面在 Y 翻转投影下按 `VK_FRONT_FACE_COUNTER_CLOCKWISE` 处理。
  - GPU 剔除（`CullPass`）：`DrawList` 不做 CPU 视锥剔除，按稳定 object slot 上传
    primitive 级包围球/紧致 AABB（空槽/隐藏/不可见实例带 inactive flag 保留槽位）。
    frustum compute 对相机与 3 个阴影级联分别做包围球测试，用原子计数器把 indirect
    命令紧凑写入按动态桶表与逐级联阴影分区的共享 args buffer；透明物体按深度排序后
    相邻同 pipeline 合为固定槽段，以固定 count + 每条命令 `instanceCount=0/1` 保序剔除。
    所有几何/阴影/透明/forward 绘制使用 `vkCmdDrawIndexedIndirectCount`。
    `excluded_from_fit` 的 ground 辅助几何带 `kCullFlagNoShadowCast`，只接收阴影不写入
    级联阴影贴图，避免巨大地形辅助网格产生异常自阴影。
  - 阴影 pass 的默认桶使用无采样的 depth-only pipeline，alpha mask/deform/custom-shadow
    材质按类型使用注册的 shadow 变体；`shadow.frag` 对 mask 材质采样 base color 并 discard。
  - 两阶段 Hi-Z 遮挡剔除：`cull_previous.comp` 先按上一帧可见性生成 phase 1 列表，
    GBuffer 第一遍绘制这些物体（写 depth + GBuffer）；`HiZPass` 用 compute 生成
    R32_SFLOAT 最大深度金字塔（mip0 1:1 拷贝 depth，后续每级取 2x2 及奇数边沿最大值，
    空像素 depth=1.0）。`cull_occlusion.comp` 把全部物体世界 AABB 投影为屏幕矩形与
    最近深度，仅当最近深度大于覆盖该矩形的所有 Hi-Z tile 最大深度（加 bias）时才
    保守剔除，并把本帧可见性写入 ping-pong 可见性 buffer；phase 2 GBuffer 只补画
    “本帧可见且上一帧不可见”的物体（load GBuffer/depth 后正常 depth test 写入）。
    透明物体也参与该测试。最终可见 draw/triangle 计数从 GPU count buffer 拷贝到
    host-visible stats buffer（transfer→host barrier），供 UI 在下一帧显示。
  - 透明物体按视空间深度从远到近绘制；高亮在 HDR 上混合并按 GBuffer 深度测试（不写
    深度），由 `FrameInput::outlines` 的 `InstanceHandle` 列表驱动。
  - 阴影为 3 层级联方向光（`ShadowCascades` 按相机视锥/拟合包围盒分割并做 texel snapping，
    3 层 2048² D32 数组纹理，3×3 PCF）；正交投影的 Vulkan Y 翻转作用于整行 clip Y；
    方向光来自 `RenderWorld::PrimaryLight()`
    （由 `DirectionalLight` 组件经 `RenderSync` 同步），曝光/环境强度来自
    `RenderSettings`。
  - AO 为屏幕空间半球采样（深度 + GBuffer 法线，R8_UNORM 目标；近似 GTAO 的可关闭
    效果），与材质 occlusion 纹理（若 glTF 提供）共同作用。
  - 光照/透明共用 `shaders/common/brdf_core.glsl` / `brdf.glsl`：GGX + height-correlated
    Smith、漫反射乘 `1-F`、clearcoat 按 Fresnel 衰减底层、IBL split-sum + 多散射能量补偿。
    `shaders/common/lighting.glsl::EvaluateLocalLights` 在默认路径通过
    `shaders/common/cluster.glsl` 按像素与视深定位 cluster 并只遍历该 cluster 的点光
    （`1/d²` + 平滑距离窗）与聚光（额外内/外锥 smoothstep），在 lighting.frag 与
    forward.frag 中与方向光一起累加。Cluster 网格由 `LightClusterPass` +
    `cluster_build.comp` 每帧从相机与光源生成：`LightClusters.hpp` 选择 32px tile、24 个
    对数视深 slice（总 cluster 数上限 32768，超大视口自动放大 tile），每个 cluster 存
    最多 32 个光源索引，超出时写 sentinel 并让该 cluster 回退全量遍历；聚光（外锥 < 90°）
    还会做保守的 cone-vs-AABB 测试（背面半空间 early-out + 轴向/径向区间上界），剔除
    在 range 球内但完全落在锥外的 cluster；关闭 `clustered_lights` /
    `--no-clustered-lights` 或 buffer 不可用时也回退全量遍历。当前仍不做局部光源阴影。
  - IBL 环境在 `GpuContext::Init` 中由 `gpu/EnvironmentBaker` 烘焙一次：程序化 studio
    equirect → SH9 辐照度 cubemap（32²）+ GGX 预滤波 cubemap（128², 6 mip）+ DFG LUT
    （128²），全部注册到 bindless。
  - 独立 Sky pass 在 lighting 之后以 far-plane depth=1.0 fullscreen triangle（独立
    `sky.vert`）配合 `LEQUAL` 深度测试只覆盖深度为 1 的像素，用逆 view-projection 重建
    视线并采样 GGX 预滤波 cubemap 的 mip0 作为 studio 背景，强度来自
    `RenderSettings::sky_intensity`；`sky_enabled` 关闭或 debug 视图时跳过并保留
    lighting 的 `clear_color` 分支。
  - TAA 在 Transparent 之后、Bloom/Tonemap 之前运行（`TaaPass` + `taa.frag`；debug 视图
    或关闭 `taa_enabled` 时自动跳过并恢复未 jitter 投影）：每帧用 16 步 Halton(2,3)
    亚像素 jitter 偏移投影矩阵（`Taa.hpp::TaaJitterPixels/ApplyProjectionJitter`），
    `RenderTargets` 维护两份全分辨率 R16G16B16A16F ping-pong history 目标；resolve 用
    上一帧**未 jitter** 的 view-projection 重投影，并加回当前 NDC jitter 使静态相机/像素
    映射到自身以累积亚像素覆盖；history 先做 3×3 邻域 min/max + 方差裁剪（variance
    gamma 1.25）抑制 ghosting，再结合 edge-preserving 深度 disocclusion（history alpha
    存线性深度，平坦区域深度不匹配时丢弃 history，高对比边缘保留累积），最后按
    `taa_blend`（默认 0.1）与当前帧混合。resize/首次帧/TAA 重新开启会重置 history；
    TAA 输出馈入 Bloom 与 Tonemap。当前仅相机 reprojection，动态物体与透明尚无逐物体
    motion vector。
  - Bloom 在 TAA 之后、Tonemap 之前运行：`RenderTargets` 维护 5 级半分辨率
    R16G16B16A16F 目标；prefilter 对 HDR（TAA 开启时为 TAA 输出，否则为原始 HDR）做
    13-tap 降采样与软膝阈值过滤（threshold 来自
    `FrameData.post_params.y`），逐级 13-tap downsample，再用 9-tap tent filter 以
    additive blend 逐级 upsample 回 mip0；Tonemap 在 ACES 前加上 `bloom * post_params.z`
    （`RenderSettings::bloom_enabled/bloom_intensity/bloom_threshold`），关闭时跳过
    Bloom pass 且不出现在 debug 视图。`FrameData.post_params` 为
    `(sky_intensity, bloom_threshold, bloom_intensity, 0)`。
  - Tonemap 对 UNORM swapchain 做 ACES + linear→sRGB 编码（debug 视图仅做 sRGB 编码），
    其 HDR 采样来自 TAA 结果或原始 HDR；清屏色在 CPU 侧 sRGB→linear 后传入，保证最终
    显示色一致。lighting/AO 的像素→NDC 重建使用 Vulkan 约定（framebuffer 行 0 对应
    NDC y = -1，`ndc.y = 2*(py+0.5)/height - 1`）。debug view 6（Shadow cascades）
    在 Tonemap 中通过 binding 11 的 `texture2DArray` 读取三级联原始深度并横向三等分显示
    （反转深度并 `pow(..., 0.3)` 增强对比、按级联着色，跳过 TAA/Bloom；即使关闭阴影也会
    强制渲染阴影 pass）。
- **上传**：单层 mip0 优先 `vkw::UploadImageDataHostCopy`（不可用时回退 staging），
  KTX2 多 mip staging 按 offset 直接写入、无 `concat`；纹理上传仅在帧前
  `RenderWorld::Commit` 中 flush（不等待），帧提交通过 timeline semaphore 等待上传器，
  KTX2 staging buffer 与 Uploader 批次在 timeline 完成后由 `CollectGarbage` 回收；
  mesh 顶点/索引走帧内 `RecordUploads` 预算上传（每帧 6 MiB，每帧槽位独立 staging
  buffer，分块上传大 mesh）；材质表通过映射内存直接写入并 flush。
  纹理 sampler 按参数在 `RenderWorld` 的 `SamplerCache` 中共享（引用计数），设备支持
  `samplerAnisotropy` 时线性过滤启用最高至 16x 各向异性。
- **UI 与交互**：`Application` 先转发 SDL 事件给 `DebugUi::ProcessEvent`，再把
  `WantCaptureMouse/Keyboard` 传给 `InputRouter::HandleEvent`；`InputRouter` 只映射
  `Action` 和指针状态，`Application`/sample 消费映射结果驱动相机。`DebugUi::Init`
  后有一个 warm-up UI 帧，保证第一帧（包括 `--capture`）就能显示完整窗口。调试窗口
  提供 “Hi-Z occlusion cull”、Sky background / sky intensity、Bloom / threshold /
  intensity、TAA / TAA blend、Clustered local lights 开关；Perf 窗口显示 Cull 与 Hi-Z 等 pass 计时，Debug
  窗口显示资产/实体/顶点统计与 GPU 可见 draw calls/triangles；Scene 窗口提供
  Add instance、Add point light / Add spot light、实体树和资产 unload 按钮；Inspector
  编辑实体组件（含点光/聚光颜色、强度、范围与锥角）。
- **多显示器 DPI**：`Window` 以 `SDL_WINDOW_HIGH_PIXEL_DENSITY` 创建；`DebugUi` 用
  `SDL_GetWindowDisplayScale` 与 `FontScaleDpi` 按帧同步，不调用 Win32 专有 DPI API。
- **跨平台约束**：渲染代码只依赖 SDL3（仅 platform/gpu/window）+ volk + 标准 C++，
  不调用 Win32 API；路径同时接受 `/` 和 `\`；着色器/UBO 使用显式布局
  （std140/430 + static_assert）；截图层仅桌面端（Android 不要传 `--screenshot`）。
  文件读写统一使用 C stdio（`std::fopen`/`fread`/`fwrite`），不要引入
  `iostream`/`fstream`/`sstream` 等 C++ 流。
  `vkwrap` 的 `Swapchain` 额外请求 `TRANSFER_SRC` usage 以支持 `--capture` 回读，并在
  能力不支持时自动省略。
- **ImGui 后端注意**：以 `IMGUI_IMPL_VULKAN_USE_VOLK` 编译（链接 `vkwrap_volk`），初始化前
  调用 `volkLoadInstance`/`volkLoadDevice`；后端使用动态渲染。`ImGuiOverlay::Record`
  使用 `ImGui::GetDrawData()`。`DebugUi` 的销毁由 `Application::Shutdown` 在
  `Renderer::Shutdown`（等待设备空闲）之后、`Engine::Shutdown` 之前调用
  `DebugUi::Shutdown(device)`。

## TODO（设计文档后续步骤）

以下按设计文档路线记录，当前未实现或仅为近似实现：

- [ ] **渲染器抽象后续**：动态桶、材质注册表/256 字节参数槽、`vkr_add_material`
  表面钩子模板、`RenderProfile` 三级拆分与动态 `FrameGraph` 已落地；尚未实现材质参数/
  `EnvironmentProfile` 的独立资产序列化与 `.vkrscene` 升版（当前环境配置仅在内存中
  通过 `RenderProfile` 传递）、编辑器按参数元数据自动生成控件、自定义后处理链
  （HDR/LDR 插入点）、材质顶点形变 `DeformVertex` 与包围盒扩张自动接入。
- [ ] **资产稳定 ID / Cooker / 流式取消**：`tools/cooker`（glTF→`.mesh/.tex/.mat/.prefab`
  + manifest、meshoptimizer 网格优化/量化、KTX2 纹理压缩、热重载与文件监视）尚未实现；
  `AssetId` 仍是路径哈希，`RequestLoad` 异步加载不可取消；当前 `AssetRegistry` 加载原始
  glTF 并在 worker 线程解码纹理，`ModelData` 尚未 cook。几何已支持增量预算上传和 GPU
  后释放 CPU 副本。
- [ ] **局部光源阴影 / Clustered 进阶**：点光源与聚光灯直接光照已使用 3D clustered 网格
  分配（`LightClusterPass` + `cluster.glsl`，每帧槽位 SSBO + 固定 cluster grid buffer，
  `PointLight`/`SpotLight` 经 `RenderSync` 同步，最多 256 盏）；后续增加点光立方阴影与
  聚光阴影贴图，并可按需细化簇（可配置 tile/slice、更紧的 cone-AABB 判定）。
- [ ] **TAA 动态/透明 motion vector · 自动曝光**：TAA 已实现相机 reprojection、邻域裁剪
  与 edge-preserving 深度 disocclusion，但动态物体与透明尚无逐物体 motion vector；
  独立自动曝光 pass 尚未实现，曝光仍由 `EnvironmentProfile::exposure` 手动传入并在
  tonemap 中完成 ACES。
- [ ] **移动端优化**：Vulkan 1.4 dynamic rendering local read 合并 GBuffer/Lighting，
  允许 GBuffer 作为 transient attachment；提供关闭 AO 等邻域效果的开关，并在真机测带宽，
  必要时再评估 forward+。
- [ ] **精确 GTAO**：当前 `AoPass` 为屏幕空间半球采样近似（深度 + GBuffer 法线），后续
  替换为完整 GTAO horizon 搜索，并保持可关闭。
- [ ] **环境烘焙迁移到 compute**：当前 `gpu/EnvironmentBaker` 用一次全屏渲染烘焙 SH9
  辐照度、GGX 预滤波与 DFG LUT；后续可改为 compute shader 预计算并缓存到磁盘。
- [ ] **DrawList 增量更新**：mesh arena 已支持区间分配与帧内预算上传；`DrawList` 仍每帧
  从 `RenderWorld` 实例重建并整缓冲写入 object buffer，后续按脏区间更新。材质表/纹理
  已支持逐项创建、采样器共享与延迟释放。
- [ ] **游戏子系统与编辑器完整功能**：physics（Jolt）、audio（miniaudio）、动画混合
  （ozz）、action 映射文件、job system、独立离屏渲染目标（编辑器视口）与 ImGui
  undo/redo、拾取 ID buffer、play mode 等未实现；目前仅完成模块边界、EnTT 世界、
  RenderSync/prefab/基础序列化与最小示例游戏。
- [ ] **动态几何/蒙皮**：当前 `RenderWorld` mesh arena 面向静态 mesh 与节点动画；蒙皮
  compute 与动态顶点更新尚未接入。

## 验证与约定补充

- **自定义材质**：`vkr_add_material(target NAME <name> SURFACE <file> PASSES gbuffer shadow
  [PARAM_SIZE n] [BLEND opaque|masked|blend] [DOUBLE_SIDED])` 生成
  `vkr_material_<name>.h`（`vkr::generated::MakeMaterialType_<name>()`），材质文件只实现
  `bool EvaluateSurface(SurfaceInput, uint64_t params, out MaterialSurface)`；参数块使用
  `std140/scalar` buffer_reference 从 `params` 地址读取，不能声明为 `const` 引用类型。
  示例 `games/sample/shaders/dissolve.glsl`（程序化溶解、unlit、masked shadow）。
- **自动化测试**：`tests/` 下 `vkr_tests` 使用 doctest（`TestMain.cpp` 仅提供
  `DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN`）并通过 CTest 运行（World/TransformSystem/
  序列化严格校验与往返/Schema 一致性/DrawList/ShadowCascades/TAA jitter/LightCluster 网格
  配置/slot 复用/资产路径与动画暂停行为）；可用
  `ctest --test-dir build/<preset> --output-on-failure` 或 `build/.../tests/vkr_tests.exe`
  直接运行。
- **验证方式**：`VK_LAYER_VALIDATE_SYNC=1`（或旧 `VK_LAYER_ENABLES=...`）打开
  synchronization validation 跑 smoke test；`--frames N --no-ui`、`--capture`、
  `--no-taa`、`--no-clustered-lights`、多模型 `--add-model`、`--scene`/`--save-scene`、
  `--occlusion` 和 resize 路径都应在 validation 下无错误、退出无对象泄漏。
- **画面回归**：重构前基线截图保存在本地临时目录用于像素对比；相机组件由 glTF 矩阵
  提取 TRS 驱动，初始视角与旧版存在亚像素数值差异，属于预期。
