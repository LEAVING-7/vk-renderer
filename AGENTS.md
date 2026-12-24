# vk-renderer 项目说明（AGENTS.md）

本文档记录项目结构、依赖、构建方式、实现约定与注意事项，供开发与自动化代理参考。
面向用户的简介见 `README.md`。

## 项目定位

基于 `vkwrap`（Vulkan 1.4 薄封装）的 glTF 渲染器：SDL3 窗口 + swapchain +
深度附件动态渲染，cgltf 导入场景、PNG/KTX2 材质纹理、GLM 线性代数、Dear
ImGui 调试 UI。

- `vkr_renderer` 静态库拆分职责：`RenderContext`（共享 SDL/Vulkan 设备、分配/上传器、
  bindless 注册表与 material layout）、`SceneAssets`（外部模型读取 + GPU 上传：解析
  glTF 并上传顶点/索引、纹理、材质 SSBO 与环境纹理）、`Renderer`（只使用外部提供的
  SceneAssets 进行渲染）、`Application`（组合根，负责命令行/场景加载与拖放换模）。
  `src/app/SdlMain.cpp` 只定义 `SDL_MAIN_USE_CALLBACKS` 入口并把四个 SDL 回调转发给
  `vkr::Application`，SDL main 脚手架与渲染器实现完全隔离，不提供传统 `main()`。
- 顶层 `vk_renderer` 是通用 glTF 查看器（`--model <path>` 必填，可用
  `--no-ui` 隐藏调试界面）；`examples/vintage_car` 调用同一渲染器库，通过
  `VKR_DEFAULT_MODEL_PATH` 编译定义预设 vintage-car 场景路径。
- 代码风格、格式化与静态检查配置沿用 vkwrap；后续 renderer 侧的通用改进可以按同样风格
  回流到 vkwrap。

## Submodule

依赖均从 GitHub 上游拉取并固定在具体提交：

| 路径 | 上游 | 版本 |
| --- | --- | --- |
| `third_party/vkwrap` | `https://github.com/LEAVING-7/vkwrap.git` | `d522a76`（main） |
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

## 构建与运行

```powershell
cmake --preset win-clang-debug
cmake --build build/win-clang-debug

# vintage-car 示例（configure 时按锁定提交下载到 build/.../assets/vintage-car/，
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
  4 粗糙度 / 5 UV 棋盘格），也可在调试窗口切换。
- `--turntable`：启动即开启轨道模式自动旋转（转盘展示）。
- `--draw-mode <indirect|instanced>`：场景绘制路径（默认 indirect 多-draw，instance data 走 SSBO；
  instanced 为直接绘制 + 顶点输入实例属性），也可在调试窗口 Rendering 区单选切换。
- `--no-shadows`：禁用方向光阴影（默认开启，调试窗口也可切换）。
- `--anim-time <sec>`：启动时把首个动画定位到指定时间（静态姿势验证用）。
- `--capture`：第一帧后回读交换链写出 `screenshot_ui_<n>.ppm`（调试窗口按钮同功能）。
- `--screenshot <frames>`：传给截图层的帧列表，例如 `0`、`1,3`、`0-4-2` 或 `all`。
- `--screenshot-dir <dir>`：截图输出目录，默认当前工作目录，不存在时自动创建。
- `--screenshot-format <format>`：截图层色彩格式设置，默认使用 swapchain 色彩空间。

## 目录结构

```
CMakeLists.txt        顶层构建：include cmake/ 模块 + vkr_renderer 库 + 可执行目标
CMakePresets.json     win-clang-debug / win-clang-release
cmake/
  ThirdParty.cmake    子模块与第三方目标（vkwrap/SDL/ImGui/zlib/spng/KTX 等）
  SceneAssets.cmake   固定提交的场景资源下载与 SHA256 校验
src/
  app/                 SdlMain.cpp（SDL_MAIN_USE_CALLBACKS 入口）、Application.*（组合根/场景加载换模）、Options.*（启动选项与命令行解析）、RenderContext.*（共享 SDL/Vulkan 上下文与 bindless/material layout）、Renderer.*（只负责渲染，使用外部 SceneAssets）
  core/                AppState.hpp（UI 与渲染器共享状态）、Log.hpp（应用日志）、MathUtil.hpp、GpuCommon.hpp
  camera/              CameraController.hpp/cpp（轨道/FPS 相机、模式互转、场景取景）
  animation/           AnimationPlayer.hpp/cpp（glTF 动画采样与播放状态）
  scene/               GltfLoader（cgltf + mmap 导入）、SceneAssets（外部场景持有/GPU 上传/环境纹理）、SceneGpu（场景 GPU 资源）、TextureLoader（PNG/KTX2 解码，视图复用 libktx/解码缓冲）
  render/              PipelineSet（管线布局与全部管线变体）、BindlessResources（Set 2 注册表，槽位由 SlotPool 代数池管理）、ShaderLayout.hpp（UBO/SSBO/push 常量镜像）
  ui/                  DebugUi 上下文/后端 + 按窗口拆分的 DebugUi{Scene,Inspector,Animation,Debug,Perf}.cpp
  platform/            FileMapping.hpp/cpp（只读 mmap：Win32/POSIX）、Screenshot.hpp/cpp（VK_LAYER_LUNARG_screenshot 层配置）
shaders/
  gbuffer/lighting/tonemap/forward + instanced/indirect.vert  Deferred 管线着色器（编译期嵌入为 SPIR-V 头文件）
examples/vintage_car/ 调用 vkr_renderer 渲染 vintage-car 场景的示例 exe（默认 extended 变体）
examples/veach_ajar/  同上，渲染 veach-ajar（玻璃/发光材质 + 嵌入 PNG 纹理）场景
examples/animated_cube/ 同上，仓库内自制动画立方体（TRS 通道动画播放验证）
third_party/          vkwrap / SDL / cgltf / glm / libspng / zlib / imgui 子模块
```

## 实现要点

- 入口：`SdlMain.cpp` 顶部定义 `SDL_MAIN_USE_CALLBACKS 1` 并包含 `SDL3/SDL_main.h`，由
  SDL 提供 `main`/`WinMain` 包装并调用四个回调；`SDL_AppInit` 先调用
  `SDL_Init(SDL_INIT_VIDEO)`（SDL 视频子系统生命周期归 SDL 入口所有，`RenderContext`
  假设视频已初始化），再分配 `vkr::Application` 作为
  `appstate`（示例通过 `VKR_DEFAULT_MODEL_PATH` 宏预设默认模型），回调转发到
  `Application::HandleEvent` / `Application::Iterate`，`SDL_AppQuit` 调用
  `Application::Shutdown` 并释放。`Application` 先初始化 `RenderContext`，在外部解析并
  上传 `SceneAssets`，再创建 `Renderer` 并调用 `Renderer::Init(*scene_)`；拖放换模也由
  `Application` 解析新场景、等待设备空闲、销毁旧 `SceneAssets`、清空 bindless、上传新场景后
  再调用 `Renderer::SetScene`。`Renderer` 不再读取模型文件、解码纹理或上传材质/顶点。
- 命令行解析独立在 `src/app/Options.hpp/cpp`：`ParseOptions(argc, argv, default_model_path)`
  解析全部启动参数为纯数据 `Options`（模型路径、帧数、UI/相机/调试/阴影/绘制模式、动画
  起始时间、截图配置与 `--capture`）；示例通过 `VKR_DEFAULT_MODEL_PATH` 提供默认模型路径；
  参数缺失/非法/未知时用 `vkr::log::Error` 报错并打印 usage 后返回 `std::nullopt`。
  `SdlMain.cpp` 只负责调用解析器并把 `Options` 交给 `Application`；`Application` 驱动
  `RenderContext`/`SceneAssets`/`Renderer` 生命周期。
- 窗口/表面：`SDL_CreateWindow(..., SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE)` 创建窗口，
  `SDL_Vulkan_GetInstanceExtensions` 取得所需实例扩展，
  `SDL_Vulkan_CreateSurface` 创建 `VkSurfaceKHR`，`SDL_Vulkan_DestroySurface` 在销毁
  窗口前释放表面。
- 资源所有权与析构：`Application::Shutdown` 顺序为 `Renderer::Shutdown`（等待设备空闲 →
  ImGui 后端 → 每帧描述符/目标/管线 → swapchain）→ `SceneAssets::Shutdown`（等待空闲 →
  注销环境/纹理 → `SceneGpu::Shutdown` 释放纹理/顶点索引/材质池与集合）→
  `RenderContext::Shutdown`（bindless、material layout、uploader、allocator、surface、device、
  instance、窗口）。各 `Shutdown` 幂等，`SDL_AppQuit` 与析构函数都可安全调用。
  `RenderContext` 持有持久 bindless 布局/集合与 material layout（跨换模重用管线）；
  `SceneGpu` 的材质描述符集合使用自己的小 pool，换模只需重建 Renderer 的 frame/pass 描述符池。
- 动态渲染（无 `VkRenderPass` / `VkFramebuffer`）：`swapchain.Image()` / `ImageView()`
  作为颜色附件、`D32_SFLOAT` 深度图作为深度附件（均在 `VK_IMAGE_LAYOUT_GENERAL` 约定下），
  ImGui 在同一命令缓冲的第二段仅颜色附件（`LOAD`）中绘制。
- `vkw::FrameSync` 用一条时间线信号量做帧节流；`vkw::Swapchain` 管理每图像 present
  信号量与每 in-flight 槽位 acquire 信号量，二者数量解耦。全局 UBO 按槽位双缓冲。
- 每个 `SDL_AppIterate` 通过 `SDL_GetWindowSizeInPixels` 读取像素尺寸；尺寸变化、
  `VK_ERROR_OUT_OF_DATE_KHR` / `VK_SUBOPTIMAL_KHR` 时等待设备空闲并重建 swapchain 与深度图，
  重新初始化 `FrameSync` 并按需扩充每槽位命令池/命令缓冲；最小化（尺寸为 0）时
  `SDL_Delay(10)` 后返回 `SDL_APP_CONTINUE`。
- 事件：`SDL_EVENT_QUIT`、`SDL_EVENT_WINDOW_CLOSE_REQUESTED` 或 ESC 键返回
  `SDL_APP_SUCCESS` 正常退出；F1 切换调试 UI；`C` 键或调试窗口单选动态切换相机模式。
  轨道模式：左键轨道/RMB 平移/滚轮缩放；FPS 模式：拖拽看向（yaw/pitch）、
  WASD + Q/E 移动（物理扫描码、Shift 加速、滚轮调速，UI 文本框捕获键盘时不响应移动键，
  失焦时清空按键状态）。事件先转发 `ImGui_ImplSDL3_ProcessEvent`（经 `DebugUi`）。
  两种模式切换时经眼位/朝向互算保持当前视角不变；重置视图回到轨道模式的 glTF 相机位姿。
- 场景导入（`GltfLoader`）：cgltf 解析后遍历默认场景节点树，保留层级与每节点局部 TRS
  （矩阵节点分解为 TRS，顶点保持网格局部空间，按 cgltf mesh 指针缓存共享网格）；
  非三角形图元跳过计数。材质取 PBR 金属-粗糙度因子/贴图、法线缩放、发射、alpha 模式与
  截断、双面、clearcoat 因子、specular/ior 派生的电介质 F0（强透射材质近似为半透明混合）。
  首个相机节点世界矩阵与逐像素参数被保留作初始视图；包围盒拟合排除名称含 "ground"
  的网格/材质（大幅地面会撑爆拟合范围）。
- 场景管理（`Renderer`）：每帧按节点索引序（父先子后）合成世界矩阵，并一次性遍历可见场景
  生成 draw list（逐图元分类到不透明/双面/镜像/线框/透明五类、按类分组）；逐图元按网格
  包围球做双视锥测试——相机视锥供 GBuffer/透明，拟合后的光源视锥供阴影铸影者，
  两组参数在写参数缓冲时分别过滤（indirect 的 `firstInstance` 携带实例下标，instanced
  直接跳过条目）。逐 draw 的
  instance data（模型矩阵 + 法线矩阵列 + 材质索引，128 字节/record）有两种供给方式：
  indirect 模式走 Set 0 的 instance SSBO（`gl_InstanceIndex` 取实例下标，索引由参数的
  `firstInstance` 携带），
  instanced 模式走顶点输入实例属性（binding 1）；两种模式参数/实例缓冲均按帧槽位双缓冲、
  每帧由 draw list 重写。镜像节点（行列式为负）改用反向绕序管线。
  Scene 窗口显示完整场景树（首次全展开，含相机标记）与逐节点可见性勾选；
  Inspector 窗口编辑选中节点的名称、可见性与局部平移/欧拉角旋转（XYZ，`angleAxis` 互逆
  变换）/缩放，显示世界坐标与网格图元材质列表，并可一键重置变换；选中子树另以橙色线框
  高亮叠加。编辑状态只存在于内存，不写回文件。
- DPI 同步：窗口以 `SDL_WINDOW_HIGH_PIXEL_DENSITY` 创建，`InitImGui` 时用
  `SDL_GetWindowDisplayScale` 按内容缩放比执行 `ScaleAllSizes` 比值缩放并设置
  `FontScaleDpi`；`RenderFrame` 每帧轮询该缩放（跨显示器移动/系统缩放变更自动跟随）。
  该组 API 跨平台（Windows/Android 均有），不要改用 Win32 专有 DPI 接口。
- 场景导入：`GltfLoader` 用 cgltf 自定义文件回调 + `MappedFile`（Win32/POSIX mmap）读取
  glTF/GLB/外部 buffer，整个加载期以 `MappingPool` 持有映射；图像 `GltfImage::encoded` 是
  指向映射的 `span`（base64 等非映射源才回退为 owned bytes），不再复制图像字节。`TextureData`
  的 `levels` 也是视图：PNG 解码/程序化环境指向 `owned_pixels`，KTX2 指向由 `storage` 保持
  存活的 libktx 对象，不再逐层拷贝或拼接 `concat`。
- 纹理导入（`TextureLoader`）：嵌入式（bufferView）与外链图片字节统一解码——PNG 经
  libspng 解为 RGBA8 后在 GPU 生成 mip 链；KTX2 经 libktx 读取，未压缩/块压缩格式保留
  文件 VkFormat 与全部 mip 层直传，BasisU 转码为 RGBA8。sRGB 标记由材质槽位决定
  （base/emissive 为 sRGB，metalrough/normal 为线性）。缺失/失败的纹理回退为实色 dummy。
- 上传路径（`SceneGpu`/`SceneAssets`，由外部 `SceneAssets::Upload` 驱动）：单层 mip0 优先走
  `vkw::UploadImageDataHostCopy`（`vkCopyMemoryToImage`，要求设备支持且图像带
  `VK_IMAGE_USAGE_HOST_TRANSFER_BIT`，不可用时回退 `Uploader::UploadImageData`），随后 GPU
  `GenerateMipmaps`；多层 KTX2 仍用 staging 但按 offset 直接写入、不构造 `concat`；顶点/索引
  仍走 `Uploader::UploadBuffer`。材质 SSBO（`HostBufferDesc` CPU_ONLY 映射内存）直接写到
  `Mapped()` 指针后 `Flush()`，无 `material_data` 临时 vector；材质 descriptor set 从
  `SceneGpu` 自己的小 pool 分配。程序化环境纹理与环境注册也由 `SceneAssets::Upload` 完成。
- 渲染为 Deferred：阴影通道后，不透明（含 alpha-test）几何写 GBuffer（RGB16F 的
  基色/金属度、法线/粗糙度、发射/clearcoat 与 R32_UINT 材质索引附件 + D32 深度），
  全屏光照通道读 GBuffer 与材质 SSBO 计算线性 HDR，BLEND 材质再以独立前向管线混入
  HDR 并按 GBuffer 深度测试，选中高亮同理，最后全屏 tonemap（曝光 + ACES）写入
  交换链。管线通过 `vkw::GraphicsPipelineBuilder` 创建（viewport/scissor 动态，
  GBuffer 单面/双面/镜像/线框变体共用顶点输入与深度格式），GLSL 由 vkwrap 的
  `vkwrap_embed_spirv` 在构建期编译并嵌入，无需运行时读取 SPIR-V 文件。
- 描述符布局（全部管线共用同一 `VkPipelineLayout`，四个集合每通道都绑定）：
  Set 0 Frame（三份 UBO 指向同一每槽位缓冲的 256 字节对齐子区段：Camera 含
  `view_proj`/`inv_view_proj`、Frame 含视口/时间/debug 模式/曝光/清屏色/环境索引、
  Lighting 含光源与光源 VP/阴影参数/IBL 强度；另有 binding 3 的 instance-data SSBO
  每槽位一份，indirect 顶点着色器在顶点阶段读）；Set 1 Pass（GBuffer float×3 +
  材质 ID 索引 + 深度 + 阴影比较采样器 + HDR 目标，随尺寸重建，resize 时只重写
  描述符）；Set 2 Bindless（`BindlessResources` 注册表：Sampled Images[1024] /
  Storage Images[64] / Storage Buffers[64] / Samplers[1024]，update-after-bind +
  partially-bound，槽位 0 为注册表自带 dummy，注册返回带代数的句柄（`Handle{index, generation}`，
  着色器只用 index 部分），单项注销即回收槽位并使旧句柄失效，换模时 `Clear()` 整表递增代数后重新登记，
  设备不支持 descriptor indexing 时 `Init` 直接失败）；Set 3 Material（全场材质
  打包为一份 std430 SSBO，GBuffer 阶段由 instance data 的材质索引取用，光照阶段由
  GBuffer 的材质 ID 附件取用）。纹理的 image/sampler 索引各存在材质 SSBO 中，
  缺失槽位指向实色 dummy 的索引并以 tex_flags 关闭采样。注意 UBO 子区段偏移必须
  满足 `minUniformBufferOffsetAlignment`（实现为 256 对齐，见 `ShaderLayout.hpp`）。
- 跨平台约束（目标含 Android 移植）：渲染代码只依赖 SDL3 + volk + 标准 C++，
  不调用 Win32 API；路径处理同时接受 `/` 与 `\` 分隔符；着色器/UBO 结构用显式布局
  （std140 块、push 常量 static_assert 尺寸）；截图层仅桌面端（Android 上不要传
  `--screenshot`，层缺失时实例创建会失败）。KTX 的 `find_package` 提示路径含本机
  绝对路径，但只是 HINTS，不影响其他机器（无 KTX 时需 `-DKTX_DIR` 指向本地安装）。
- ImGui 后端注意：Vulkan 后端以 `IMGUI_IMPL_VULKAN_USE_VOLK` 编译（链接 `vkwrap_volk`），
  初始化前调用 `volkLoadInstance`/`volkLoadDevice` 加载全局函数指针（vkwrap 只填自己的
  分发表；用 loader 直调原型会让同名 volk 变量抢先满足符号导致跳进数据段崩溃）。
  后端使用动态渲染（`UseDynamicRendering` + `PipelineRenderingCreateInfo`）。
- UI 与渲染器分离：`DebugUi`（`src/ui/DebugUi.*`）独立拥有 ImGui 上下文/后端、场景树选中
  状态与全部窗口代码；`Renderer` 只转发 SDL 事件（`ProcessEvent`/`WantCaptureMouse`）、
  每帧轮询显示缩放、填 `UiContext`（场景指针 + `CameraState`/`LightingState`/
  `RenderSettings` 状态结构体 + `FrameStats` 快照 + 重置视图/适配模型回调）后调用
  `BeginFrame`/`Build`/`EndFrame`，录制时仅提交 `DebugUi::DrawData()`，选中节点经
  `SelectedNode()` 供高亮通道使用。移植 UI 到别的窗口层只需替换 `DebugUi`。
- 动画播放：加载器保留 glTF 通道（sampler 时间轴 + 输出值，LINEAR/STEP/CUBICSPLINE，
  目标节点经加载时的 cgltf 节点指针表映射）；`Renderer` 每帧按播放状态推进时间并采样写入
  节点局部 TRS（旋转 slerp、其余分量线性/样条插值）。Animation 窗口可选择动画、播放/暂停、
  拖动时间轴、调速、循环与重置姿势；换模时动画状态随新场景重置（默认选中首个动画）。
  UI 截图捕获（按钮或 `--capture`）在呈现前把交换链图像拷入主机暂存缓冲，呈现后等待空闲
  剥离 alpha 通道写出 PPM（4bpp 格式才支持）。
- 日志与诊断：应用代码统一用 `core/Log.hpp` 的 `vkr::log::Error/Warning`
  （`[vkr][error]` 前缀写 stderr），不再调用 `vkw::ReportError`。实例创建时在
  `InstanceCreateInfo::diagnostic_sink` 传入 `vkr::log::FrameworkDiagnostic`：
  框架自身报错不再调用 `vkSubmitDebugUtilsMessageEXT`，一律直接在实例上调该回调；
  无实例上下文的框架诊断（如 SPIR-V 反射）没有实例可调、直接丢弃，验证信使消息也转发同一回调。注意该回调改造目前是 vkwrap
  子模块的本地修改（`DebugUtils.hpp`/`Instance.hpp`/`DebugUtils.cpp`/`Instance.cpp`），
  尚未推上游，子模块升级时需留意冲突。
- 环境光照（IBL 近似）：`TextureLoader::MakeProceduralEnvironment` 生成 256×128
  程序化等距柱状棚拍环境（天空渐变 + 地平线辉光 + 方位调制模拟灯箱，mip 在上传时生成）；
  光照通道以粗糙度选 mip 的反射矢量采样做高光、用最粗 mip 做漫射辐照（经 LightingData
  的 `env_params.x` 强度缩放，clearcoat 层单独采样），解决纯方向光下金属发黑、清漆无反射的问题。
- 阴影：单级联方向光阴影图（2048² D32、比较采样器、3×3 PCF）。光源 VP 每帧按拟合
  包围盒在光空间的极值拟合并写入 Set 0 的 LightingData（`light_view_proj` + `shadow_params.x`
  强度开关 + `shadow_params.y` 世界/texel 供法线偏移）；阴影通道在 GBuffer 通道前同命令缓冲
  以深度专用管线渲染（可见节点、跳过 BLEND 材质），通道间以屏障保证采样可见性（`GENERAL` 约定）。
- 检视与展示辅助：调试显示模式经 FrameData `misc.z` 传给光照/前向着色器（绕过光照直出
  基色/法线/金属度/粗糙度/UV 棋盘格，tonemap 见 debug 模式时跳过 ACES）；轨道模式自动旋转按 dt 累加方位角（拖拽时暂停）；
  调试窗口带帧时间曲线图（原始帧时环形缓冲）、VSync 即时重建开关与 ImGui Demo 窗口开关；
  Perf 窗口（调试窗口勾选开启）显示上一帧各 GPU 通道的 timestamp 计时
  （Shadow/GBuffer/Lighting/Transparency/Tonemap/UI 分段 + GPU 总时长；查询池按槽位
  分区、创建与 resize 后全量 reset，`BeginFrame` 等待槽位后无阻塞回读，首帧显示采集中）；
  适配模型按拟合包围盒与垂直/水平 FOV 算距离并居中轨道目标；拖拽文件到窗口
  （`SDL_EVENT_DROP_FILE`，路径字符串须在事件处理内立即复制）经 `LoadModel` 运行时换模
  ——先解析新场景，成功才销毁旧 GPU 资源、重置描述符池/集合与 Bindless 注册表、重传场景并
  重置相机与选中状态，失败保留旧场景。
- `CMakeLists.txt` 直接 `add_subdirectory(third_party/SDL)` 并通过 SDL 官方子系统选项裁剪，
  复用 vkwrap 导出的 `vkwrap_apply_options` 与
  `third_party/vkwrap/cmake/ShaderCompiler.cmake`（`vkwrap_embed_spirv`），并显式设置
  `VKWRAP_BUILD_TESTS=OFF`、`VKWRAP_BUILD_EXAMPLES=OFF` 避免作为子工程时构建 vkwrap 的
  测试与示例。vintage-car 资源在 configure 时按锁定提交下载并校验 SHA256（.bin 走
  `media.githubusercontent.com`，因为它在仓库中是 Git LFS 文件）。

## 代码风格约定

- 格式以 vkwrap 的 `.clang-format` 为准（Google 风格、2 空格缩进、100 列、
  `PointerAlignment: Right`、`auto fn(...) -> Ret` 尾置返回类型、`SeparateDefinitionBlocks`）。
  修改 C++ 文件后执行 `clang-format -i`，可用
  `clang-format --dry-run --Werror <files>` 校验。
- `.clang-tidy` 与 vkwrap 基本一致，仅 `HeaderFilterRegex` 适配本项目
  `[\/](include|src)[\/]`；clang-tidy 23 的部分新检查（如 `modernize-use-std-print`）
  在 vkwrap 中同样未强制通过，当前以 clang-format 为准。
- 命名遵循 `.clang-tidy`：类型/函数 PascalCase，变量/成员 snake_case，私有成员后缀 `_`，
  常量 `k` 前缀；命名空间 `vkr` 放渲染器自有组件（如 `Renderer`、`ScreenshotConfig`），`vkw`
  为框架。
- 不使用 C++ iostream/流库；输出使用 `std::printf` / `std::fprintf`。
- 可失败操作返回 `VkResult` / bool 或通过 `vkw::ReportError` 报告；明显不应失败的编程前提
  使用 `VKW_ASSERT`。框架不依赖异常/RTTI。
- 新增第三方源文件置于 `third_party/<name>` 并以 submodule 固定上游提交；`.clang-format-ignore`
  与 `.clang-tidy` 已排除第三方目录。KTX 例外：使用本机安装包，不加子模块。
