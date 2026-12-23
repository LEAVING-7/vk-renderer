# vk-renderer 项目说明（AGENTS.md）

本文档记录项目结构、依赖、构建方式、实现约定与注意事项，供开发与自动化代理参考。
面向用户的简介见 `README.md`。

## 项目定位

基于 `vkwrap`（Vulkan 1.4 薄封装）的最小渲染器起点，目前是一个 SDL3 窗口 +
swapchain + 动态渲染的彩色三角形 hello world。

- `src/SdlMain.cpp` 只定义 `SDL_MAIN_USE_CALLBACKS` 入口并把四个 SDL 回调转发给
  `vkr::Main`（`src/Main.hpp` / `src/Main.cpp`）；SDL main 脚手架与实际渲染器类完全隔离，
  不提供传统 `main()`。
- 代码风格、格式化与静态检查配置沿用 vkwrap；后续 renderer 侧的通用改进可以按同样风格
  回流到 vkwrap。
- 原 Win32 窗口/Surface 辅助代码已被 SDL3 版本取代；`Screenshot` 辅助代码最初取自
  vkwrap 的 `examples/common`。

## Submodule

两个依赖均从 GitHub 上游拉取并固定在具体提交：

| 路径 | 上游 | 版本 |
| --- | --- | --- |
| `third_party/vkwrap` | `https://github.com/LEAVING-7/vkwrap.git` | `d522a76`（main） |
| `third_party/SDL` | `https://github.com/libsdl-org/SDL.git` | `release-3.4.22`（`4efb4a0`） |

首次 clone 未递归时执行：

```powershell
git submodule update --init --recursive
```

## 依赖与工具链

- Vulkan SDK 1.4（`VULKAN_SDK` 环境变量，提供头文件、Volk、VMA、SPIRV-Reflect 与
  `glslangValidator`）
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

# 无限制运行，关闭窗口或按 ESC 退出
.\build\win-clang-debug\vk_renderer.exe

# 渲染 N 帧后退出
.\build\win-clang-debug\vk_renderer.exe --frames 60

# 使用 Vulkan SDK 的 VK_LAYER_LUNARG_screenshot 抓帧（输出 <dir>/<frame>.ppm）
.\build\win-clang-debug\vk_renderer.exe --frames 3 `
  --screenshot 0 --screenshot-dir shots

# Release 构建
cmake --preset win-clang-release
cmake --build build/win-clang-release
```

### 命令行参数

- `--frames <N>`：提交并呈现 N 帧后正常退出；缺省或 `0` 表示持续运行到窗口关闭或按 ESC。
- `--screenshot <frames>`：传给截图层的帧列表，例如 `0`、`1,3`、`0-4-2` 或 `all`。
- `--screenshot-dir <dir>`：截图输出目录，默认当前工作目录，不存在时自动创建。
- `--screenshot-format <format>`：截图层色彩格式设置，默认使用 swapchain 色彩空间。

## 目录结构

```
CMakeLists.txt        顶层构建：vkwrap submodule + SDL3 submodule + vk_renderer
CMakePresets.json     win-clang-debug / win-clang-release
src/
  SdlMain.cpp         SDL_MAIN_USE_CALLBACKS 入口，仅转发 SDL 回调到 vkr::Main
  Main.hpp/cpp        vkr::Main：AppState、窗口/swapchain/管线与三角形绘制
  Screenshot.hpp/cpp  VK_LAYER_LUNARG_screenshot 层配置
shaders/
  triangle.vert/frag  编译期嵌入为 SPIR-V 头文件（triangle_*_spv.h）
third_party/vkwrap    git submodule（https://github.com/LEAVING-7/vkwrap.git）
third_party/SDL       git submodule（https://github.com/libsdl-org/SDL.git，release-3.4.22）
```

## 实现要点

- 入口：`SdlMain.cpp` 顶部定义 `SDL_MAIN_USE_CALLBACKS 1` 并包含 `SDL3/SDL_main.h`，由
  SDL 提供 `main`/`WinMain` 包装并调用四个回调；`SDL_AppInit` 分配 `vkr::Main` 作为
  `appstate`，`SDL_AppEvent` / `SDL_AppIterate` 转发到 `Main::HandleEvent` / `Main::Iterate`
  并把 `Main::Result` 映射为 `SDL_AppResult`，`SDL_AppQuit` 调用 `Main::Shutdown` 并释放。
  `Main.hpp` 不包含 SDL 头文件（仅前向声明 `SDL_Window` / `SDL_Event`），`Main.cpp` 负责
  实际窗口、Vulkan 与帧循环逻辑。
- 窗口/表面：`SDL_CreateWindow(..., SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE)` 创建窗口，
  `SDL_Vulkan_GetInstanceExtensions` 取得所需实例扩展，
  `SDL_Vulkan_CreateSurface` 创建 `VkSurfaceKHR`，`SDL_Vulkan_DestroySurface` 在销毁
  窗口前释放表面。
- `vkr::Main` 析构顺序（`Shutdown`）：等待设备空闲 → 清空命令缓冲/命令池 → `FrameSync` →
  pipeline → pipeline layout → swapchain → surface → device → instance →
  `SDL_DestroyWindow`；`Shutdown` 幂等，`SDL_AppQuit` 与析构函数都可安全调用。
- 动态渲染（无 `VkRenderPass` / `VkFramebuffer`），`swapchain.Image()` / `ImageView()`
  直接作为 `VkRenderingAttachmentInfo` 的颜色附件（`VK_IMAGE_LAYOUT_GENERAL` 约定）。
- `vkw::FrameSync` 用一条时间线信号量做帧节流；`vkw::Swapchain` 管理每图像 present
  信号量与每 in-flight 槽位 acquire 信号量，二者数量解耦。
- 每个 `SDL_AppIterate` 通过 `SDL_GetWindowSizeInPixels` 读取像素尺寸；尺寸变化、
  `VK_ERROR_OUT_OF_DATE_KHR` / `VK_SUBOPTIMAL_KHR` 时等待设备空闲并重建 swapchain，
  重新初始化 `FrameSync` 并按需扩充每槽位命令池/命令缓冲；最小化（尺寸为 0）时
  `SDL_Delay(10)` 后返回 `SDL_APP_CONTINUE`。
- 事件：`SDL_EVENT_QUIT`、`SDL_EVENT_WINDOW_CLOSE_REQUESTED` 或 ESC 键返回
  `SDL_APP_SUCCESS` 正常退出。
- 管线通过 `vkw::GraphicsPipelineBuilder` 创建（viewport/scissor 动态，默认空顶点输入，
  顶点由 `gl_VertexIndex` 在顶点着色器中生成）；GLSL 由 vkwrap 的 `vkwrap_embed_spirv`
  在构建期编译并嵌入，无需运行时读取 SPIR-V 文件。
- `CMakeLists.txt` 直接 `add_subdirectory(third_party/SDL)` 并通过 SDL 官方子系统选项裁剪
  （不新增自定义 SDL 编译脚本），复用 vkwrap 导出的 `vkwrap_apply_options` 与
  `third_party/vkwrap/cmake/ShaderCompiler.cmake`（`vkwrap_embed_spirv`），并显式设置
  `VKWRAP_BUILD_TESTS=OFF`、`VKWRAP_BUILD_EXAMPLES=OFF` 避免作为子工程时构建 vkwrap 的
  测试与示例。

## 代码风格约定

- 格式以 vkwrap 的 `.clang-format` 为准（Google 风格、2 空格缩进、100 列、
  `PointerAlignment: Right`、`auto fn(...) -> Ret` 尾置返回类型、`SeparateDefinitionBlocks`）。
  修改 C++ 文件后执行 `clang-format -i`，可用
  `clang-format --dry-run --Werror <files>` 校验。
- `.clang-tidy` 与 vkwrap 基本一致，仅 `HeaderFilterRegex` 适配本项目
  `[\\/](include|src)[\\/]`；clang-tidy 23 的部分新检查（如 `modernize-use-std-print`）
  在 vkwrap 中同样未强制通过，当前以 clang-format 为准。
- 命名遵循 `.clang-tidy`：类型/函数 PascalCase，变量/成员 snake_case，私有成员后缀 `_`，
  常量 `k` 前缀；命名空间 `vkr` 放渲染器自有组件（如 `Main`、`ScreenshotConfig`），`vkw`
  为框架。
- 不使用 C++ iostream/流库；输出使用 `std::printf` / `std::fprintf`。
- 可失败操作返回 `VkResult` / bool 或通过 `vkw::ReportError` 报告；明显不应失败的编程前提
  使用 `VKW_ASSERT`。框架不依赖异常/RTTI。
- 新增第三方源文件置于 `third_party/<name>` 并以 submodule 固定上游提交；`.clang-format-ignore`
  与 `.clang-tidy` 已排除第三方目录。
