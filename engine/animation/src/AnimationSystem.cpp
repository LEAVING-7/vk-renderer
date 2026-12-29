#include "animation/AnimationSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vkr {
namespace {

void SampleAnimationChannel(const AnimationChannel &channel, float time, World &world,
                            entt::entity entity) {
  const std::size_t stride = channel.interpolation == Interpolation::kCubicSpline ? 3U : 1U;
  const std::size_t key_count = std::min(channel.times.size(), channel.values.size() / stride);
  if (key_count == 0 || !world.Registry().valid(entity)) {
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
  if (segment + 1 < key_count && channel.interpolation != Interpolation::kStep) {
    const float span = channel.times[segment + 1] - channel.times[segment];
    const float alpha = span > 0.0F ? (clamped - channel.times[segment]) / span : 0.0F;
    if (channel.interpolation == Interpolation::kCubicSpline && span > 0.0F) {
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
    } else if (channel.path == AnimationChannel::Path::kRotation) {
      const glm::vec4 va = key_value(segment);
      const glm::vec4 vb = key_value(segment + 1);
      glm::quat qa(va.w, va.x, va.y, va.z);
      glm::quat qb(vb.w, vb.x, vb.y, vb.z);
      if (glm::dot(qa, qb) < 0.0F) {
        qb = -qb;
      }
      const glm::quat interpolated = glm::normalize(glm::slerp(qa, qb, alpha));
      result = glm::vec4(interpolated.x, interpolated.y, interpolated.z, interpolated.w);
    } else {
      result = glm::mix(key_value(segment), key_value(segment + 1), alpha);
    }
  }
  LocalTransform *local = world.Registry().try_get<LocalTransform>(entity);
  if (local == nullptr) {
    return;
  }
  switch (channel.path) {
    case AnimationChannel::Path::kTranslation:
      local->translation = glm::vec3(result.x, result.y, result.z);
      break;
    case AnimationChannel::Path::kScale:
      local->scale = glm::vec3(result.x, result.y, result.z);
      break;
    case AnimationChannel::Path::kRotation: {
      const glm::quat rotation = glm::normalize(glm::quat(result.w, result.x, result.y, result.z));
      local->rotation = rotation;
      break;
    }
  }
  world.MarkTransformDirty(entity);
}

}  // namespace

void AnimationSystem::Load(const World &world, const AssetRegistry &assets, float start_time) {
  state_ = AnimationState{};
  active_asset_ = {};
  for (const entt::entity root : world.Registry().view<PrefabRoot>()) {
    const AssetId asset = world.Registry().get<PrefabRoot>(root).asset;
    const ModelData *model = assets.Model(asset);
    if (model != nullptr && !model->animations.empty()) {
      active_asset_ = asset;
      break;
    }
  }
  if (active_asset_.Valid()) {
    state_.current = 0;
    if (start_time >= 0.0F) {
      state_.time = start_time;
    }
  }
  force_sample_ = true;
}

void AnimationSystem::SelectAsset(AssetId asset) {
  active_asset_ = asset;
  state_ = AnimationState{};
  state_.current = 0;
  force_sample_ = true;
}

void AnimationSystem::Update(double delta_seconds, World &world, const AssetRegistry &assets) {
  if (!active_asset_.Valid() || state_.current < 0) {
    return;
  }
  const AssetId active_asset = active_asset_;
  const ModelData *model = assets.Model(active_asset);
  if (model == nullptr || static_cast<std::size_t>(state_.current) >= model->animations.size()) {
    return;
  }
  const bool was_playing = force_sample_ || state_.playing;
  const Animation &selected = model->animations[static_cast<std::size_t>(state_.current)];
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
  const bool changed = was_playing || active_asset != sampled_asset_
                       || state_.current != sampled_current_ || state_.time != sampled_time_;
  if (!changed) {
    // Paused and unchanged: leave manually edited transforms untouched.
    return;
  }
  for (const entt::entity root : world.Registry().view<PrefabRoot>()) {
    const PrefabRoot &prefab = world.Registry().get<PrefabRoot>(root);
    if (prefab.asset != active_asset_) {
      continue;
    }
    for (const AnimationChannel &channel : selected.channels) {
      if (channel.node < 0
          || static_cast<std::size_t>(channel.node) >= prefab.node_entities.size()) {
        continue;
      }
      SampleAnimationChannel(channel, state_.time, world,
                             prefab.node_entities[static_cast<std::size_t>(channel.node)]);
    }
  }
  sampled_asset_ = active_asset;
  sampled_current_ = state_.current;
  sampled_time_ = state_.time;
  force_sample_ = false;
}

}  // namespace vkr
