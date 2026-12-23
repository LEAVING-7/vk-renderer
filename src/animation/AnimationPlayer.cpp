#include "animation/AnimationPlayer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vkr {
namespace {

void SampleAnimationChannel(const GltfAnimationChannel &channel, float time, GltfSceneNode &node) {
  const std::size_t stride = channel.interpolation == GltfInterpolation::kCubicSpline ? 3U : 1U;
  const std::size_t key_count = std::min(channel.times.size(), channel.values.size() / stride);
  if (key_count == 0) {
    return;
  }
  const auto key_value = [&](std::size_t key) -> glm::vec4 {
    const std::array<float, 4> &value = channel.values[key * stride + (stride == 3 ? 1U : 0U)];
    return glm::vec4(value[0], value[1], value[2], value[3]);
  };
  const float clamped = std::clamp(time, channel.times.front(), channel.times.back());
  std::size_t segment = 0;
  while (segment + 1 < key_count && channel.times[segment + 1] <= clamped) {
    ++segment;
  }
  glm::vec4 result = key_value(segment);
  if (segment + 1 < key_count && channel.interpolation != GltfInterpolation::kStep) {
    const float span = channel.times[segment + 1] - channel.times[segment];
    const float alpha = span > 0.0F ? (clamped - channel.times[segment]) / span : 0.0F;
    if (channel.interpolation == GltfInterpolation::kCubicSpline && span > 0.0F) {
      const glm::vec4 p0 = key_value(segment);
      const glm::vec4 p1 = key_value(segment + 1);
      const std::array<float, 4> &out_raw = channel.values[segment * stride + 2];
      const std::array<float, 4> &in_raw = channel.values[(segment + 1) * stride];
      const glm::vec4 m0 = glm::vec4(out_raw[0], out_raw[1], out_raw[2], out_raw[3]) * span;
      const glm::vec4 m1 = glm::vec4(in_raw[0], in_raw[1], in_raw[2], in_raw[3]) * span;
      const float a2 = alpha * alpha;
      const float a3 = a2 * alpha;
      result = (2.0F * a3 - 3.0F * a2 + 1.0F) * p0 + (a3 - 2.0F * a2 + alpha) * m0
               + (-2.0F * a3 + 3.0F * a2) * p1 + (a3 - a2) * m1;
    } else if (channel.path == GltfAnimationChannel::Path::kRotation) {
      const glm::vec4 va = key_value(segment);
      const glm::vec4 vb = key_value(segment + 1);
      glm::quat qa(va.w, va.x, va.y, va.z);
      glm::quat qb(vb.w, vb.x, vb.y, vb.z);
      if (glm::dot(qa, qb) < 0.0F) {
        qb = -qb;  // shortest path
      }
      const glm::quat interpolated = glm::normalize(glm::slerp(qa, qb, alpha));
      result = glm::vec4(interpolated.x, interpolated.y, interpolated.z, interpolated.w);
    } else {
      result = glm::mix(key_value(segment), key_value(segment + 1), alpha);
    }
  }
  switch (channel.path) {
    case GltfAnimationChannel::Path::kTranslation:
      node.translation[0] = result.x;
      node.translation[1] = result.y;
      node.translation[2] = result.z;
      break;
    case GltfAnimationChannel::Path::kScale:
      node.scale[0] = result.x;
      node.scale[1] = result.y;
      node.scale[2] = result.z;
      break;
    case GltfAnimationChannel::Path::kRotation: {
      const glm::quat rotation = glm::normalize(glm::quat(result.w, result.x, result.y, result.z));
      node.rotation[0] = rotation.x;
      node.rotation[1] = rotation.y;
      node.rotation[2] = rotation.z;
      node.rotation[3] = rotation.w;
      break;
    }
  }
}

// Samples `animation` at `time` and writes the pose into the scene nodes.
void SampleAnimation(const GltfAnimation &animation, float time, GltfScene &scene) {
  for (const GltfAnimationChannel &channel : animation.channels) {
    if (channel.node >= 0 && static_cast<std::size_t>(channel.node) < scene.nodes.size()) {
      SampleAnimationChannel(channel, time, scene.nodes[static_cast<std::size_t>(channel.node)]);
    }
  }
}

}  // namespace

void AnimationPlayer::Load(const GltfScene &scene, float start_time) {
  state_ = AnimationState{};
  if (!scene.animations.empty()) {
    state_.current = 0;
    if (start_time >= 0.0F) {
      state_.time = start_time;
    }
  }
}

void AnimationPlayer::Update(double delta_seconds, GltfScene &scene) {
  if (state_.current < 0 || static_cast<std::size_t>(state_.current) >= scene.animations.size()) {
    return;
  }
  const GltfAnimation &selected = scene.animations[static_cast<std::size_t>(state_.current)];
  if (state_.playing) {
    state_.time += static_cast<float>(delta_seconds) * state_.speed;
    if (state_.time > selected.duration) {
      if (state_.loop && selected.duration > 0.0F) {
        state_.time = std::fmod(state_.time, selected.duration);
      } else {
        state_.time = selected.duration;
        state_.playing = false;
      }
    }
  }
  SampleAnimation(selected, state_.time, scene);
}

}  // namespace vkr
