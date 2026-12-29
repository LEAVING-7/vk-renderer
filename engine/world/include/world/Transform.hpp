#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "asset/ModelData.hpp"

namespace vkr {

// Editable local TRS transform (translation, quaternion rotation, scale).
struct LocalTransform {
  glm::vec3 translation{0.0F, 0.0F, 0.0F};
  glm::quat rotation{1.0F, 0.0F, 0.0F, 0.0F};  // w, x, y, z
  glm::vec3 scale{1.0F, 1.0F, 1.0F};

  [[nodiscard]]
  auto Matrix() const -> glm::mat4 {
    return glm::translate(glm::mat4(1.0F), translation) * glm::mat4_cast(rotation)
           * glm::scale(glm::mat4(1.0F), scale);
  }

  static auto FromNodeTemplate(const NodeTemplate &node) -> LocalTransform {
    return LocalTransform{
        .translation = glm::vec3(node.translation[0], node.translation[1], node.translation[2]),
        .rotation =
            glm::quat(node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]),
        .scale = glm::vec3(node.scale[0], node.scale[1], node.scale[2]),
    };
  }
};

}  // namespace vkr
