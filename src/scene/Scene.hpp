#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "asset/ModelData.hpp"
#include "scene/Transform.hpp"

namespace vkr {

struct SceneInstance {
  // Maps ModelData node index -> Scene node index.
  std::vector<std::int32_t> node_map;
};

// Structure-of-arrays runtime scene. ModelData is the immutable asset; Scene
// owns instances and mutable per-node state (local transforms, visibility,
// lights, cached world matrices). Parents always precede children.
struct SceneNodes {
  std::vector<std::int32_t> parent;
  std::vector<Transform> local;
  std::vector<Transform> initial;
  std::vector<glm::mat4> world;
  std::vector<std::int32_t> mesh;  // index into ModelData::meshes, -1 = none
  std::vector<std::vector<std::int32_t>> children;
  std::vector<std::string> names;
  // bit0: visible, bit1: world matrix dirty, bit2: camera node
  std::vector<std::uint8_t> flags;
};

class Scene final {
 public:
  static constexpr std::uint8_t kFlagVisible = 1U << 0;
  static constexpr std::uint8_t kFlagDirty = 1U << 1;
  static constexpr std::uint8_t kFlagCamera = 1U << 2;

  // Instantiates all node templates from `model` into runtime nodes.
  void Instantiate(std::shared_ptr<const ModelData> model);

  // Adds another instance of the same asset under a synthetic root transform.
  // Returns the new instance index, or -1 when no model is loaded.
  auto AppendInstance(const Transform &root_transform = {}) -> std::int32_t;

  [[nodiscard]]
  auto InstanceCount() const -> std::size_t {
    return instances_.size();
  }

  [[nodiscard]]
  auto InstanceNodeMap(std::size_t instance) const -> const std::vector<std::int32_t> & {
    return instances_[instance].node_map;
  }

  [[nodiscard]]
  auto NodeCount() const -> std::size_t {
    return nodes_.parent.size();
  }

  [[nodiscard]]
  auto Nodes() -> SceneNodes & {
    return nodes_;
  }

  [[nodiscard]]
  auto Nodes() const -> const SceneNodes & {
    return nodes_;
  }

  [[nodiscard]]
  auto Model() -> const ModelData & {
    return *model_;
  }

  [[nodiscard]]
  auto Model() const -> const ModelData & {
    return *model_;
  }

  [[nodiscard]]
  auto ModelPtr() const -> const std::shared_ptr<const ModelData> & {
    return model_;
  }

  [[nodiscard]]
  auto NodeVisible(std::int32_t node) const -> bool {
    return node >= 0 && static_cast<std::size_t>(node) < nodes_.flags.size()
           && (nodes_.flags[static_cast<std::size_t>(node)] & kFlagVisible) != 0;
  }

  void SetNodeVisible(std::int32_t node, bool visible);

  [[nodiscard]]
  auto IsCameraNode(std::int32_t node) const -> bool {
    return node >= 0 && static_cast<std::size_t>(node) < nodes_.flags.size()
           && (nodes_.flags[static_cast<std::size_t>(node)] & kFlagCamera) != 0;
  }

  void SetLocal(std::int32_t node, const Transform &local);
  void MarkDirty(std::int32_t node);
  void MarkAllDirty();

  // Recomputes only dirty subtrees; world matrices are cached between frames.
  void UpdateWorldMatrices();

  [[nodiscard]]
  auto WorldMatrix(std::int32_t node) const -> const glm::mat4 & {
    return nodes_.world[static_cast<std::size_t>(node)];
  }

  void ResetPose();

  [[nodiscard]]
  auto Camera() const -> const Camera & {
    return model_->camera;
  }

  [[nodiscard]]
  auto CameraNode() const -> std::int32_t {
    return model_->camera_node;
  }

  [[nodiscard]]
  auto SourcePath() const -> const std::string & {
    return model_->source_path;
  }

  [[nodiscard]]
  auto HasBounds() const -> bool {
    return model_->has_bounds;
  }

  [[nodiscard]]
  auto FitMin() const -> glm::vec3 {
    return glm::vec3(model_->fit_min[0], model_->fit_min[1], model_->fit_min[2]);
  }

  [[nodiscard]]
  auto FitMax() const -> glm::vec3 {
    return glm::vec3(model_->fit_max[0], model_->fit_max[1], model_->fit_max[2]);
  }

  // Current world-space bounds of visible mesh geometry (follows animation and
  // appended instances). When `exclude_from_fit` is set, ground-like helper
  // primitives excluded from camera framing are skipped.
  auto ComputeWorldBounds(glm::vec3 &out_min, glm::vec3 &out_max, bool exclude_from_fit) const
      -> bool;

 private:
  std::shared_ptr<const ModelData> model_;
  SceneNodes nodes_;
  std::vector<SceneInstance> instances_;
};

}  // namespace vkr
