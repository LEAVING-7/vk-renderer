#pragma once

#include <memory>
#include <string>

#include "render/BindlessResources.hpp"
#include "scene/GltfLoader.hpp"
#include "scene/SceneGpu.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"

namespace vkr {

// External scene producer: owns the CPU-side GltfScene and all GPU resources
// uploaded from it (vertex/index buffers, textures, material SSBO/set and the
// procedural environment texture). Model parsing and upload happen here,
// outside the renderer; Renderer only consumes a ready SceneAssets instance.
class SceneAssets final {
 public:
  SceneAssets() = default;
  SceneAssets(const SceneAssets &) = delete;
  auto operator=(const SceneAssets &) -> SceneAssets & = delete;
  ~SceneAssets();

  // Parses the model into CPU structures. Keeps any previous state intact on
  // failure (call before touching old GPU resources when reloading).
  auto LoadCpu(const std::string &path) -> bool;

  // Uploads the parsed scene and its environment/materials using the shared
  // bindless registry and material layout supplied by the application context.
  auto Upload(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
              BindlessResources &bindless, const vkw::DescriptorSetLayout &material_layout) -> bool;

  // Releases GPU resources and bindless registrations. Requires an idle device;
  // idempotent and safe to call from the destructor after a successful Upload.
  void Shutdown(BindlessResources &bindless);

  [[nodiscard]]
  auto Scene() -> GltfScene & {
    return *scene_;
  }

  [[nodiscard]]
  auto Scene() const -> const GltfScene & {
    return *scene_;
  }

  [[nodiscard]]
  auto Gpu() -> SceneGpu & {
    return gpu_;
  }

  [[nodiscard]]
  auto Gpu() const -> const SceneGpu & {
    return gpu_;
  }

  [[nodiscard]]
  auto EnvTexture() const -> const GpuTexture & {
    return env_texture_;
  }

  [[nodiscard]]
  auto Ready() const -> bool {
    return ready_;
  }

 private:
  const vkw::Device *device_ = nullptr;
  BindlessResources *bindless_ = nullptr;
  std::unique_ptr<GltfScene> scene_;
  SceneGpu gpu_;
  GpuTexture env_texture_;
  bool ready_ = false;
};

}  // namespace vkr
