# vk-renderer

基于 [`vkwrap`](https://github.com/LEAVING-7/vkwrap)（Vulkan 1.4 薄封装）的最小渲染器起点：
当前是一个 Win32 窗口 + swapchain + 动态渲染的彩色三角形 hello world。
`vkwrap` 通过 git submodule 从 GitHub 上游拉取，放在 `third_party/vkwrap`。

代码风格、格式化与静态检查配置沿用 vkwrap（`.clang-format` / `.clang-tidy` / `.clangd`），
窗口与截图辅助代码最初取自 vkwrap 的 `examples/common`；后续 renderer 侧的通用改进
可以按同样风格回流到 vkwrap。

## 依赖

- Vulkan SDK 1.4（`VULKAN_SDK` 环境变量，提供头文件、Volk、VMA、SPIRV-Reflect 与 `glslangValidator`）
- CMake ≥ 3.31、Ninja、`clang++`（MSVC ABI，C++23）
- 初始化 submodule（首次 clone 未递归时）：

```powershell
git submodule update --init --recursive
```

## 构建与运行（Windows / clang++ + Ninja）

```powershell
cmake --preset win-clang-debug
cmake --build build/win-clang-debug

# 无限制运行，关闭窗口（WM_CLOSE）或按 ESC 退出
.\build\win-clang-debug\vk_renderer.exe

# 渲染 N 帧后退出
.\build\win-clang-debug\vk_renderer.exe --frames 60

# 使用 Vulkan SDK 的 VK_LAYER_LUNARG_screenshot 抓帧（帧号从 0 开始，输出 .ppm）
.\build\win-clang-debug\vk_renderer.exe --frames 3 `
  --screenshot 0 --screenshot-dir shots
```

Release 构建：

```powershell
cmake --preset win-clang-release
cmake --build build/win-clang-release
```

## 命令行参数

- `--frames <N>`：提交并呈现 N 帧后退出；缺省或 `0` 表示持续运行到窗口关闭。
- `--screenshot <frames>`：传给截图层的帧列表，例如 `0`、`1,3`、`0-4-2` 或 `all`。
- `--screenshot-dir <dir>`：截图输出目录，默认当前工作目录，不存在时自动创建。
- `--screenshot-format <format>`：截图层色彩格式设置，默认使用 swapchain 色彩空间。

输出文件名为 `<dir>/<frame>.ppm`。

## 目录结构

```
CMakeLists.txt        顶层构建：add_subdirectory(third_party/vkwrap) + vk_renderer
CMakePresets.json     win-clang-debug / win-clang-release
src/
  main.cpp            窗口、Instance/Device、swapchain、管线与三角形绘制循环
  Win32Window.hpp/cpp 最小 Win32 窗口封装（消息循环、按键与鼠标输入）
  Win32Surface.hpp/cpp  VkSurfaceKHR 创建
  Screenshot.hpp/cpp  VK_LAYER_LUNARG_screenshot 层配置
shaders/
  triangle.vert/frag  编译期嵌入为 SPIR-V 头文件（triangle_*_spv.h）
third_party/vkwrap    git submodule（https://github.com/LEAVING-7/vkwrap.git）
```

## 实现要点

- 动态渲染（无 `VkRenderPass` / `VkFramebuffer`），`swapchain.Image()` / `ImageView()` 直接作为
  `VkRenderingAttachmentInfo` 的颜色附件。
- `vkw::FrameSync` 用一条时间线信号量做帧节流；`vkw::Swapchain` 管理每图像 present 信号量与
  每 in-flight 槽位 acquire 信号量，二者数量解耦。
- 窗口尺寸变化或 `VK_ERROR_OUT_OF_DATE_KHR` / `VK_SUBOPTIMAL_KHR` 时重建 swapchain 并重新
  初始化 `FrameSync` 与每槽位命令缓冲。
- 管线通过 `vkw::GraphicsPipelineBuilder` 创建（viewport/scissor 动态，默认空顶点输入，
  顶点由 `gl_VertexIndex` 在顶点着色器中生成）；GLSL 由 vkwrap 的 `vkwrap_embed_spirv`
  在构建期编译并嵌入，无需运行时读取 SPIR-V 文件。
