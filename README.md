# vk-renderer

基于 [vkwrap](https://github.com/LEAVING-7/vkwrap) 与 SDL3 的最小 Vulkan 渲染器，当前渲染一个彩色三角形。

```powershell
git submodule update --init --recursive
cmake --preset win-clang-debug
cmake --build build/win-clang-debug
.\build\win-clang-debug\vk_renderer.exe
```

详细依赖、构建、目录结构与实现说明见 [AGENTS.md](AGENTS.md)。
