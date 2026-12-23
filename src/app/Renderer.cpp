#include "app/Renderer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <functional>
#include <optional>
#include <utility>

#include "core/GpuCommon.hpp"
#include "core/Log.hpp"
#include "core/MathUtil.hpp"
#include "render/ShaderLayout.hpp"
#include "scene/TextureLoader.hpp"
#include "vkw/Common.hpp"
#include "vkw/DebugUtils.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <imgui_impl_vulkan.h>
#include <volk.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace vkr {

Renderer::Renderer(std::string default_model_path)
    : default_model_path_(std::move(default_model_path)) {}

Renderer::~Renderer() { Shutdown(false); }

void Renderer::ParseArgs(int argc, char **argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
      max_frames_ = std::atoi(argv[++i]);
    } else if (std::strcmp(argv[i], "--model") == 0 && i + 1 < argc) {
      model_path_ = argv[++i];
    } else if (std::strcmp(argv[i], "--no-ui") == 0) {
      ui_.SetVisible(false);
    } else if (std::strcmp(argv[i], "--fps") == 0) {
      start_fps_ = true;
    } else if (std::strcmp(argv[i], "--debug-view") == 0 && i + 1 < argc) {
      settings_.debug_mode = std::clamp(std::atoi(argv[++i]), 0, 5);
    } else if (std::strcmp(argv[i], "--turntable") == 0) {
      settings_.auto_rotate = true;
    } else if (std::strcmp(argv[i], "--no-shadows") == 0) {
      settings_.shadow_enabled = false;
    } else if (std::strcmp(argv[i], "--anim-time") == 0 && i + 1 < argc) {
      anim_start_time_ = static_cast<float>(std::atof(argv[++i]));
    } else if (std::strcmp(argv[i], "--capture") == 0) {
      settings_.capture_screenshot = true;
    } else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
      screenshot_.frames = argv[++i];
    } else if (std::strcmp(argv[i], "--screenshot-dir") == 0 && i + 1 < argc) {
      screenshot_.directory = argv[++i];
    } else if (std::strcmp(argv[i], "--screenshot-format") == 0 && i + 1 < argc) {
      screenshot_.format = argv[++i];
    } else if (std::strcmp(argv[i], "--draw-mode") == 0 && i + 1 < argc) {
      const char *mode = argv[++i];
      if (std::strcmp(mode, "instanced") == 0) {
        settings_.indirect_draw = false;
      } else if (std::strcmp(mode, "indirect") == 0) {
        settings_.indirect_draw = true;
      }
    }
  }
}

auto Renderer::EnsureFrameResources(std::uint32_t count) -> bool {
  const auto queue_family = device_.GraphicsQueue().family_index;
  while (pools_.size() < count) {
    pools_.emplace_back();
    if (pools_.back().Init(device_, queue_family) != VK_SUCCESS) {
      return false;
    }
    const VkCommandBuffer cmd = pools_.back().Allocate();
    if (cmd == VK_NULL_HANDLE) {
      return false;
    }
    command_buffers_.push_back(cmd);
  }
  return true;
}

auto Renderer::CreateDeferredTargets(VkExtent2D extent) -> bool {
  depth_view_.Reset();
  depth_image_.Reset();
  for (std::size_t i = 0; i < kGBufferCount; ++i) {
    gbuffer_views_[i].Reset();
    gbuffer_images_[i].Reset();
  }
  hdr_view_.Reset();
  hdr_image_.Reset();

  auto create_image = [this, extent](VkFormat format, VkImageUsageFlags usage,
                                     VkImageAspectFlags aspect, const char *name, vkw::Image &image,
                                     vkw::ImageView &view) -> bool {
    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = {extent.width, extent.height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    image = allocator_.CreateImage(image_info);
    if (!image) {
      vkr::log::Error("failed to create {} image", name);
      return false;
    }
    const VkImageViewCreateInfo view_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image.Handle(),
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = {aspect, 0, 1, 0, 1},
    };
    view = allocator_.CreateImageView(view_info);
    if (!view) {
      vkr::log::Error("failed to create {} image view", name);
      return false;
    }
    return true;
  };

  if (!create_image(kDepthFormat,
                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                        | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_DEPTH_BIT, "depth", depth_image_, depth_view_)) {
    return false;
  }
  for (std::uint32_t i = 0; i < kGBufferCount; ++i) {
    const VkFormat format = i + 1 < kGBufferCount ? kGBufferFormat : kGBufferMaterialIdFormat;
    if (!create_image(format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, "GBuffer", gbuffer_images_[i],
                      gbuffer_views_[i])) {
      return false;
    }
  }
  if (!create_image(kHdrFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, "HDR", hdr_image_, hdr_view_)) {
    return false;
  }

  // Park every target in GENERAL (the project-wide layout convention) so
  // passes can use them as attachments and sampled images without layout
  // transitions; execution dependencies are handled by barriers between
  // passes in the frame recording.
  std::uint64_t value = 0;
  if (uploader_.Record([this](VkCommandBuffer cmd) {
        vkw::CmdInitImageGeneral(device_, cmd, depth_image_.Handle(), VK_IMAGE_ASPECT_DEPTH_BIT);
        for (const vkw::Image &image : gbuffer_images_) {
          vkw::CmdInitImageGeneral(device_, cmd, image.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        }
        vkw::CmdInitImageGeneral(device_, cmd, hdr_image_.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
      }) != VK_SUCCESS
      || uploader_.Flush(value) != VK_SUCCESS || uploader_.Wait(value) != VK_SUCCESS) {
    vkr::log::Error("failed to transition deferred targets to GENERAL");
    return false;
  }
  return true;
}

auto Renderer::CreateTimestampPool() -> bool {
  if (timestamp_pool_ != VK_NULL_HANDLE) {
    device_->vkDestroyQueryPool(device_.Handle(), timestamp_pool_, nullptr);
    timestamp_pool_ = VK_NULL_HANDLE;
  }
  const VkQueryPoolCreateInfo info{
      .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
      .queryType = VK_QUERY_TYPE_TIMESTAMP,
      .queryCount = swapchain_.FramesInFlight() * kPassTimestampCount,
  };
  if (device_->vkCreateQueryPool(device_.Handle(), &info, nullptr, &timestamp_pool_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create timestamp query pool");
    return false;
  }
  // Queries must be reset before first use (reads before the first write
  // then report VK_NOT_READY instead of tripping validation).
  device_->vkResetQueryPool(device_.Handle(), timestamp_pool_, 0, info.queryCount);
  timestamp_period_ns_ = device_.Properties().limits.timestampPeriod;
  // Fresh pool: previous frame's results are gone until new writes land.
  pass_timings_.valid = false;
  return true;
}

void Renderer::UpdatePassTimings(std::uint32_t slot) {
  if (timestamp_pool_ == VK_NULL_HANDLE) {
    return;
  }
  std::array<std::uint64_t, kPassTimestampCount> ticks{};
  const VkResult result = device_->vkGetQueryPoolResults(
      device_.Handle(), timestamp_pool_, slot * kPassTimestampCount, kPassTimestampCount,
      sizeof(ticks), ticks.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
  if (result != VK_SUCCESS) {
    return;  // not written yet (first frames after pool creation); keep snapshot
  }
  const auto segment_ms = [this, &ticks](std::uint32_t index) -> float {
    return static_cast<float>(static_cast<double>(ticks[index + 1] - ticks[index])
                              * timestamp_period_ns_ / 1e6);
  };
  pass_timings_ = PassTimings{
      .valid = true,
      .shadow_ms = segment_ms(0),
      .gbuffer_ms = segment_ms(1),
      .lighting_ms = segment_ms(2),
      .transparency_ms = segment_ms(3),
      .tonemap_ms = segment_ms(4),
      .ui_ms = segment_ms(5),
      .total_ms = segment_ms(0) + segment_ms(1) + segment_ms(2) + segment_ms(3) + segment_ms(4)
                  + segment_ms(5),
  };
}

void Renderer::WritePassTimestamp(VkCommandBuffer cmd, std::uint32_t slot, std::uint32_t index) {
  if (timestamp_pool_ == VK_NULL_HANDLE) {
    return;
  }
  device_->vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, timestamp_pool_,
                               slot * kPassTimestampCount + index);
}

auto Renderer::CreateDescriptorPool() -> bool {
  const std::uint32_t fif = swapchain_.FramesInFlight();
  const std::array<VkDescriptorPoolSize, 4> pool_sizes = {
      // Set 0: three uniform buffers per frame slot.
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3 * fif},
      // Set 1: GBuffer attachments + depth + HDR sampled images.
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kGBufferCount + 2},
      // Set 1: shadow map + material-id attachment combined samplers.
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
      // Set 0: three uniform buffers + one instance SSBO per frame slot.
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, fif + 1},
  };
  return descriptor_pool_.Init(device_, pool_sizes, fif + 2) == VK_SUCCESS;
}

auto Renderer::CreateFrameSets() -> bool {
  frame_sets_.clear();
  for (std::size_t slot = 0; slot < frame_ubos_.size(); ++slot) {
    vkw::DescriptorSet set = descriptor_pool_.Allocate(frame_layout_);
    if (!set) {
      return false;
    }
    const VkDescriptorBufferInfo infos[3] = {
        VkDescriptorBufferInfo{frame_ubos_[slot].Handle(), offsetof(FrameUniforms, camera),
                               sizeof(CameraUbo)},
        VkDescriptorBufferInfo{frame_ubos_[slot].Handle(), offsetof(FrameUniforms, frame),
                               sizeof(FrameData)},
        VkDescriptorBufferInfo{frame_ubos_[slot].Handle(), offsetof(FrameUniforms, lighting),
                               sizeof(LightingData)},
    };
    if (slot >= instance_buffers_.size()) {
      vkr::log::Error("frame slot {} has no instance buffer", slot);
      return false;
    }
    const VkDescriptorBufferInfo instance_info{instance_buffers_[slot].Handle(), 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet writes[4];
    for (std::uint32_t binding = 0; binding < 3; ++binding) {
      writes[binding] = VkWriteDescriptorSet{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstSet = set.Handle(),
          .dstBinding = binding,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
          .pBufferInfo = &infos[binding],
      };
    }
    writes[3] = VkWriteDescriptorSet{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set.Handle(),
        .dstBinding = 3,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .pBufferInfo = &instance_info,
    };
    set.Update(std::span(writes, 4));
    frame_sets_.push_back(std::move(set));
  }
  return true;
}

auto Renderer::EnsureDrawBuffers() -> bool {
  instance_buffers_.clear();
  arg_buffers_.clear();
  std::uint32_t primitive_count = 1;
  if (scene_ != nullptr) {
    // Capacity must bound per-frame draw items, which expand per node
    // occurrence: a mesh shared by several nodes contributes its primitives
    // once per node, so counting unique meshes would undersize the buffers.
    std::uint32_t total = 0;
    for (const GltfSceneNode &node : scene_->nodes) {
      if (node.mesh >= 0 && static_cast<std::size_t>(node.mesh) < scene_->meshes.size()) {
        total += static_cast<std::uint32_t>(
            scene_->meshes[static_cast<std::size_t>(node.mesh)].primitives.size());
      }
    }
    if (total > 0) {
      primitive_count = total;
    }
  }
  // At least four slots so a frames-in-flight change on swapchain recreate
  // cannot outgrow the allocation (frame UBOs share the same assumption).
  const std::uint32_t slots = std::max<std::uint32_t>(swapchain_.FramesInFlight(), 4);
  instance_buffers_.reserve(slots);
  arg_buffers_.reserve(slots);
  for (std::uint32_t slot = 0; slot < slots; ++slot) {
    vkw::Buffer instance_buffer = allocator_.CreateBuffer(
        HostBufferDesc(static_cast<VkDeviceSize>(primitive_count * sizeof(InstanceData)),
                       VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_VERTEX_BUFFER_BIT));
    if (!instance_buffer) {
      vkr::log::Error("failed to create instance data buffer");
      return false;
    }
    instance_buffers_.push_back(std::move(instance_buffer));
    std::array<vkw::Buffer, kArgBufferCount> slot_args{};
    for (std::uint32_t category = 0; category < kArgBufferCount; ++category) {
      slot_args[category] = allocator_.CreateBuffer(HostBufferDesc(
          static_cast<VkDeviceSize>(primitive_count * sizeof(VkDrawIndexedIndirectCommand)),
          VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT));
      if (!slot_args[category]) {
        vkr::log::Error("failed to create indirect argument buffer");
        return false;
      }
    }
    arg_buffers_.push_back(std::move(slot_args));
  }
  return true;
}

void Renderer::BuildDrawList(const std::vector<glm::mat4> &worlds) {
  draw_items_.clear();
  draw_category_bases_.fill(0);
  draw_category_counts_.fill(0);
  draw_visible_counts_.fill(0);
  draw_shadow_visible_count_ = 0;
  last_draw_calls_ = 0;
  last_triangles_ = 0;
  if (scene_ == nullptr || !scene_gpu_.Ready()) {
    return;
  }
  const bool wireframe = settings_.wireframe
                         && (settings_.indirect_draw ? pipelines_.WireframeAvailable()
                                                     : pipelines_.WireframeInstancedAvailable());
  std::function<void(std::int32_t)> visit_subtree = [&](std::int32_t node_index) {
    const GltfSceneNode &node = scene_->nodes[static_cast<std::size_t>(node_index)];
    if (!node.visible) {
      return;
    }
    if (node.mesh >= 0 && static_cast<std::size_t>(node.mesh) < scene_->meshes.size()) {
      const glm::mat4 &world = worlds[static_cast<std::size_t>(node_index)];
      const bool mirrored = glm::determinant(glm::mat3(world)) < 0.0F;
      const GltfMesh &mesh = scene_->meshes[static_cast<std::size_t>(node.mesh)];
      // World bounding sphere of this mesh occurrence (conservative under
      // non-uniform scale via the largest basis-column length), tested
      // against both the camera and the light frustum once per node.
      bool camera_visible = true;
      bool shadow_visible = true;
      if (mesh.has_bounds) {
        const glm::vec3 bounds_min(mesh.bounds_min[0], mesh.bounds_min[1], mesh.bounds_min[2]);
        const glm::vec3 bounds_max(mesh.bounds_max[0], mesh.bounds_max[1], mesh.bounds_max[2]);
        const glm::vec3 local_center = (bounds_min + bounds_max) * 0.5F;
        const float local_radius = glm::length(bounds_max - bounds_min) * 0.5F;
        const glm::vec3 center = glm::vec3(world * glm::vec4(local_center, 1.0F));
        const float scale =
            std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
                      glm::length(glm::vec3(world[2]))});
        const float radius = local_radius * scale;
        camera_visible = camera_frustum_.Intersects(center, radius);
        shadow_visible = light_frustum_.Intersects(center, radius);
      }
      for (const GltfMeshPrimitive &primitive : mesh.primitives) {
        const GpuMaterial &material = scene_gpu_.Materials()[primitive.material];
        DrawCategory category = DrawCategory::kOpaque;
        if (material.alpha_mode == GltfAlphaMode::kBlend) {
          category = DrawCategory::kTransparent;
        } else if (wireframe) {
          category = DrawCategory::kWireframe;
        } else if (material.double_sided) {
          category = DrawCategory::kDoubleSided;
        } else if (mirrored) {
          category = DrawCategory::kMirrored;
        }
        draw_items_.push_back(DrawItem{
            .first_index = primitive.first_index,
            .index_count = primitive.index_count,
            .category = category,
            .instance = MakeInstanceData(world, static_cast<std::uint32_t>(primitive.material)),
            .camera_visible = camera_visible,
            .shadow_visible = shadow_visible,
        });
        if (camera_visible) {
          ++last_draw_calls_;
          last_triangles_ += primitive.index_count / 3;
        }
      }
    }
    for (const std::int32_t child : node.children) {
      visit_subtree(child);
    }
  };
  for (std::size_t i = 0; i < scene_->nodes.size(); ++i) {
    if (scene_->nodes[i].parent < 0) {
      visit_subtree(static_cast<std::int32_t>(i));
    }
  }
  // Group by category (counting placement) so instance indices are
  // contiguous per category and the shadow-casting prefix stays contiguous.
  for (const DrawItem &item : draw_items_) {
    ++draw_category_counts_[static_cast<std::uint32_t>(item.category)];
  }
  std::uint32_t base = 0;
  std::array<std::uint32_t, kDrawCategoryCount> cursors{};
  for (std::uint32_t category = 0; category < kDrawCategoryCount; ++category) {
    draw_category_bases_[category] = base;
    cursors[category] = base;
    base += draw_category_counts_[category];
  }
  draw_grouped_.assign(draw_items_.size(), DrawItem{});
  for (const DrawItem &item : draw_items_) {
    draw_grouped_[cursors[static_cast<std::uint32_t>(item.category)]++] = item;
  }
  draw_items_.swap(draw_grouped_);
  // Visible counts drive the indirect draw counts (and stats above already
  // reflect camera visibility).
  for (const DrawItem &item : draw_items_) {
    if (item.camera_visible) {
      ++draw_visible_counts_[static_cast<std::uint32_t>(item.category)];
    }
    if (item.shadow_visible && item.category != DrawCategory::kTransparent) {
      ++draw_shadow_visible_count_;
    }
  }
}

auto Renderer::WriteDrawBuffers(std::uint32_t slot) -> bool {
  if (slot >= instance_buffers_.size() || slot >= arg_buffers_.size()) {
    vkr::log::Error("frame slot {} has no draw buffers", slot);
    return false;
  }
  instance_scratch_.clear();
  instance_scratch_.reserve(draw_items_.size());
  for (const DrawItem &item : draw_items_) {
    instance_scratch_.push_back(item.instance);
  }
  if (!instance_scratch_.empty() && !instance_buffers_[slot].Write(std::span(instance_scratch_))) {
    vkr::log::Error("failed to write instance data buffer");
    return false;
  }
  if (!settings_.indirect_draw) {
    return true;
  }
  // Argument generation applies this frame's frustum tests: category args
  // keep camera-visible items, shadow args keep light-visible casters.
  // firstInstance carries the global instance index (gl_InstanceID), so
  // filtered subsets need no contiguity.
  const auto write_args = [this, slot](std::uint32_t arg_index, std::uint32_t begin,
                                       std::uint32_t end, bool shadow_filter) -> bool {
    arg_scratch_.clear();
    for (std::uint32_t i = begin; i < end; ++i) {
      const DrawItem &item = draw_items_[i];
      if (shadow_filter ? !item.shadow_visible : !item.camera_visible) {
        continue;
      }
      arg_scratch_.push_back(VkDrawIndexedIndirectCommand{
          .indexCount = item.index_count,
          .instanceCount = 1,
          .firstIndex = item.first_index,
          .vertexOffset = 0,
          .firstInstance = static_cast<std::uint32_t>(i),
      });
    }
    return arg_scratch_.empty()
           || arg_buffers_[slot][arg_index].Write(std::as_bytes(std::span(arg_scratch_)));
  };
  for (std::uint32_t category = 0; category < kDrawCategoryCount; ++category) {
    const std::uint32_t begin = draw_category_bases_[category];
    if (!write_args(category, begin, begin + draw_category_counts_[category], false)) {
      vkr::log::Error("failed to write indirect argument buffer");
      return false;
    }
  }
  // Shadow args are the opaque categories (instance prefix [0, transparent base)).
  if (!write_args(kShadowArgIndex, 0,
                  draw_category_bases_[static_cast<std::uint32_t>(DrawCategory::kTransparent)],
                  true)) {
    vkr::log::Error("failed to write shadow indirect argument buffer");
    return false;
  }
  return true;
}

auto Renderer::CategoryPipeline(DrawCategory category) const -> VkPipeline {
  if (settings_.indirect_draw) {
    switch (category) {
      case DrawCategory::kOpaque:
        return pipelines_.Opaque();
      case DrawCategory::kDoubleSided:
        return pipelines_.OpaqueDoubleSided();
      case DrawCategory::kMirrored:
        return pipelines_.OpaqueMirrored();
      case DrawCategory::kWireframe:
        return pipelines_.Wireframe();
      case DrawCategory::kTransparent:
        return pipelines_.Transparent();
      case DrawCategory::kCount:
        break;
    }
  } else {
    switch (category) {
      case DrawCategory::kOpaque:
        return pipelines_.OpaqueInstanced();
      case DrawCategory::kDoubleSided:
        return pipelines_.OpaqueDoubleSidedInstanced();
      case DrawCategory::kMirrored:
        return pipelines_.OpaqueMirroredInstanced();
      case DrawCategory::kWireframe:
        return pipelines_.WireframeInstanced();
      case DrawCategory::kTransparent:
        return pipelines_.TransparentInstanced();
      case DrawCategory::kCount:
        break;
    }
  }
  return VK_NULL_HANDLE;
}

void Renderer::UpdatePassSet() {
  if (!pass_set_) {
    return;
  }
  VkDescriptorImageInfo gbuffer_infos[kGBufferCount - 1];
  for (std::uint32_t i = 0; i + 1 < kGBufferCount; ++i) {
    gbuffer_infos[i] = VkDescriptorImageInfo{.imageView = gbuffer_views_[i].Handle(),
                                             .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  }
  const VkDescriptorImageInfo material_id_info{
      .sampler = bindless_.DummyNearestSampler(),
      .imageView = gbuffer_views_[kGBufferCount - 1].Handle(),
      .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkDescriptorImageInfo depth_info{.imageView = depth_view_.Handle(),
                                         .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkDescriptorImageInfo shadow_info{.sampler = shadow_sampler_.Handle(),
                                          .imageView = shadow_view_.Handle(),
                                          .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkDescriptorImageInfo hdr_info{.imageView = hdr_view_.Handle(),
                                       .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkWriteDescriptorSet writes[5] = {
      VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           .dstSet = pass_set_.Handle(),
                           .dstBinding = 0,
                           .descriptorCount = kGBufferCount - 1,
                           .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                           .pImageInfo = gbuffer_infos},
      VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           .dstSet = pass_set_.Handle(),
                           .dstBinding = 1,
                           .descriptorCount = 1,
                           .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                           .pImageInfo = &material_id_info},
      VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           .dstSet = pass_set_.Handle(),
                           .dstBinding = 2,
                           .descriptorCount = 1,
                           .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                           .pImageInfo = &depth_info},
      VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           .dstSet = pass_set_.Handle(),
                           .dstBinding = 3,
                           .descriptorCount = 1,
                           .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                           .pImageInfo = &shadow_info},
      VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           .dstSet = pass_set_.Handle(),
                           .dstBinding = 4,
                           .descriptorCount = 1,
                           .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                           .pImageInfo = &hdr_info},
  };
  pass_set_.Update(std::span(writes, 5));
}

auto Renderer::CreatePassSet() -> bool {
  pass_set_ = descriptor_pool_.Allocate(pass_layout_);
  if (!pass_set_) {
    return false;
  }
  UpdatePassSet();
  return true;
}

auto Renderer::RegisterEnvironment() -> bool {
  env_texture_.bindless_image = bindless_.RegisterSampled(env_texture_.view.Handle());
  env_texture_.bindless_sampler = bindless_.RegisterSampler(env_texture_.sampler.Handle());
  if (!env_texture_.bindless_image || !env_texture_.bindless_sampler) {
    vkr::log::Error("bindless registry full while registering environment texture");
    return false;
  }
  return true;
}

auto Renderer::LoadModel(const std::string &path) -> bool {
  // Parse first: a failure here leaves the current scene untouched.
  auto new_scene = LoadGltfScene(path);
  if (new_scene == nullptr) {
    vkr::log::Error("LoadModel: keeping the current scene ('{}' failed to load)", path);
    return false;
  }
  device_->vkDeviceWaitIdle(device_.Handle());
  // Tear down GPU scene resources (descriptor sets before their pool):
  // SceneGpu unregisters its textures, the environment registration is
  // retired explicitly, and Clear() then bumps every remaining generation
  // so no handle from the old scene can validate against a reused slot.
  scene_gpu_.Shutdown(bindless_);
  frame_sets_.clear();
  pass_set_.Reset();
  descriptor_pool_.Reset();
  if (env_texture_.bindless_image) {
    static_cast<void>(bindless_.UnregisterSampled(env_texture_.bindless_image));
    env_texture_.bindless_image = {};
  }
  if (env_texture_.bindless_sampler) {
    static_cast<void>(bindless_.UnregisterSampler(env_texture_.bindless_sampler));
    env_texture_.bindless_sampler = {};
  }
  bindless_.Clear();

  scene_ = std::move(new_scene);
  model_path_ = path;
  if (!CreateDescriptorPool() || !EnsureDrawBuffers() || !CreateFrameSets() || !CreatePassSet()
      || !RegisterEnvironment()
      || !scene_gpu_.Upload(device_, allocator_, uploader_, bindless_, descriptor_pool_,
                            material_layout_, *scene_)) {
    vkr::log::Error("LoadModel: GPU upload failed for '{}'", path);
    return false;
  }
  ui_.ClearSelection();
  camera_.InitFromScene(*scene_);
  animation_.Load(*scene_, -1.0F);
  return true;
}

auto Renderer::CreateGraphicsResources(VkExtent2D extent) -> bool {
  if (swapchain_.Init(device_, device_.GraphicsQueue(), surface_, extent, true) != VK_SUCCESS) {
    return false;
  }
  if (!CreateTimestampPool()) {
    return false;
  }
  if (!CreateDeferredTargets(swapchain_.Extent())) {
    return false;
  }

  const auto make_ubo_binding = [](std::uint32_t binding) {
    return VkDescriptorSetLayoutBinding{
        .binding = binding,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
    };
  };
  const std::array<VkDescriptorSetLayoutBinding, 4> frame_bindings = {
      make_ubo_binding(0),
      make_ubo_binding(1),
      make_ubo_binding(2),
      // Instance data SSBO (indirect vertex shader reads it in vertex stage).
      VkDescriptorSetLayoutBinding{
          .binding = 3,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
      },
  };
  if (frame_layout_.Init(device_, frame_bindings) != VK_SUCCESS) {
    return false;
  }
  const std::array<VkDescriptorSetLayoutBinding, 5> pass_bindings = {
      VkDescriptorSetLayoutBinding{
          .binding = 0,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .descriptorCount = kGBufferCount - 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
      VkDescriptorSetLayoutBinding{
          .binding = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
      VkDescriptorSetLayoutBinding{
          .binding = 2,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
      VkDescriptorSetLayoutBinding{
          .binding = 3,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
      VkDescriptorSetLayoutBinding{
          .binding = 4,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
  };
  if (pass_layout_.Init(device_, pass_bindings) != VK_SUCCESS) {
    return false;
  }
  const std::array<VkDescriptorSetLayoutBinding, 1> material_bindings = {
      VkDescriptorSetLayoutBinding{
          .binding = 0,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
  };
  if (material_layout_.Init(device_, material_bindings) != VK_SUCCESS) {
    return false;
  }

  if (!bindless_.Init(device_, allocator_, uploader_)) {
    return false;
  }
  if (!CreateDescriptorPool()) {
    return false;
  }

  if (!pipelines_.Init(device_, swapchain_.Format(), frame_layout_, pass_layout_,
                       bindless_.Layout(), material_layout_)) {
    return false;
  }

  // Shadow map image/view/compare sampler (fixed size, created once).
  {
    const VkImageCreateInfo shadow_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = kDepthFormat,
        .extent = {kShadowMapSize, kShadowMapSize, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    shadow_image_ = allocator_.CreateImage(shadow_info);
    if (!shadow_image_) {
      vkr::log::Error("failed to create shadow map image");
      return false;
    }
    const VkImageViewCreateInfo shadow_view_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = shadow_image_.Handle(),
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = kDepthFormat,
        .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1},
    };
    shadow_view_ = allocator_.CreateImageView(shadow_view_info);
    const VkSamplerCreateInfo shadow_sampler_info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .mipLodBias = 0.0F,
        .anisotropyEnable = VK_FALSE,
        .maxAnisotropy = 1.0F,
        .compareEnable = VK_TRUE,
        .compareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
        .minLod = 0.0F,
        .maxLod = 0.0F,
        .borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK,
        .unnormalizedCoordinates = VK_FALSE,
    };
    shadow_sampler_ = allocator_.CreateSampler(shadow_sampler_info);
    if (!shadow_view_ || !shadow_sampler_) {
      vkr::log::Error("failed to create shadow map view/sampler");
      return false;
    }
    // Park in GENERAL like every other owned image; the shadow pass uses it
    // as a GENERAL-layout depth attachment and the lighting pass samples it.
    std::uint64_t shadow_value = 0;
    if (uploader_.Record([this](VkCommandBuffer cmd) {
          vkw::CmdInitImageGeneral(device_, cmd, shadow_image_.Handle(), VK_IMAGE_ASPECT_DEPTH_BIT);
        }) != VK_SUCCESS
        || uploader_.Flush(shadow_value) != VK_SUCCESS
        || uploader_.Wait(shadow_value) != VK_SUCCESS) {
      vkr::log::Error("failed to transition shadow map to GENERAL");
      return false;
    }
  }
  // Procedural studio environment for IBL (uploaded once; its bindless
  // registration is refreshed on every scene reload). The mip chain is
  // generated by UploadTexture; the lighting pass samples lod 0..7.
  {
    GltfSampler env_sampler{};
    env_sampler.wrap_t = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    env_texture_ = scene_gpu_.UploadTexture(device_, allocator_, uploader_,
                                            MakeProceduralEnvironment(256, 128), env_sampler);
    if (!env_texture_.valid) {
      vkr::log::Error("failed to create procedural environment texture");
      return false;
    }
    std::uint64_t env_value = 0;
    if (uploader_.Flush(env_value) != VK_SUCCESS || uploader_.Wait(env_value) != VK_SUCCESS) {
      return false;
    }
    if (!RegisterEnvironment()) {
      return false;
    }
  }

  frame_ubos_.clear();
  for (std::uint32_t slot = 0; slot < swapchain_.FramesInFlight(); ++slot) {
    vkw::Buffer ubo = allocator_.CreateBuffer(
        HostBufferDesc(sizeof(FrameUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT));
    if (!ubo) {
      return false;
    }
    frame_ubos_.push_back(std::move(ubo));
  }
  if (!EnsureDrawBuffers() || !CreateFrameSets() || !CreatePassSet()) {
    return false;
  }

  if (frame_sync_.Init(device_, swapchain_.FramesInFlight()) != VK_SUCCESS) {
    return false;
  }
  if (!EnsureFrameResources(swapchain_.FramesInFlight())) {
    return false;
  }
  return scene_gpu_.Upload(device_, allocator_, uploader_, bindless_, descriptor_pool_,
                           material_layout_, *scene_);
}

void Renderer::BindAllSets(VkCommandBuffer cmd, std::uint32_t slot) const {
  const VkPipelineLayout layout = pipelines_.Layout().Handle();
  if (slot < frame_sets_.size()) {
    vkw::CmdBindDescriptorSet(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0,
                              frame_sets_[slot]);
  }
  if (pass_set_) {
    vkw::CmdBindDescriptorSet(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, pass_set_);
  }
  if (bindless_.Set().Handle() != VK_NULL_HANDLE) {
    vkw::CmdBindDescriptorSet(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2,
                              bindless_.Set());
  }
  if (scene_gpu_.MaterialSet()) {
    vkw::CmdBindDescriptorSet(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 3,
                              scene_gpu_.MaterialSet());
  }
}

auto Renderer::PrepareFrameUniforms(std::uint32_t slot) -> Result {
  const float aspect = static_cast<float>(swapchain_.Extent().width)
                       / static_cast<float>(swapchain_.Extent().height);
  FrameUniforms uniforms{};
  const glm::mat4 view_proj = camera_.ProjectionMatrix(aspect) * camera_.ViewMatrix();
  std::memcpy(uniforms.camera.view_proj, glm::value_ptr(view_proj),
              sizeof(uniforms.camera.view_proj));
  const glm::mat4 inv_view_proj = glm::inverse(view_proj);
  std::memcpy(uniforms.camera.inv_view_proj, glm::value_ptr(inv_view_proj),
              sizeof(uniforms.camera.inv_view_proj));
  const glm::vec3 eye = camera_.EyePosition();
  uniforms.camera.camera_pos[0] = eye.x;
  uniforms.camera.camera_pos[1] = eye.y;
  uniforms.camera.camera_pos[2] = eye.z;
  uniforms.camera.camera_pos[3] = 1.0F;
  uniforms.camera.proj_params[0] = camera_.State().znear;
  uniforms.camera.proj_params[1] = camera_.State().zfar;

  uniforms.frame.viewport_size[0] = static_cast<float>(swapchain_.Extent().width);
  uniforms.frame.viewport_size[1] = static_cast<float>(swapchain_.Extent().height);
  uniforms.frame.viewport_size[2] = 1.0F / uniforms.frame.viewport_size[0];
  uniforms.frame.viewport_size[3] = 1.0F / uniforms.frame.viewport_size[1];
  uniforms.frame.misc[0] = static_cast<float>(elapsed_seconds_);
  uniforms.frame.misc[1] = static_cast<float>(frames_presented_);
  uniforms.frame.misc[2] = static_cast<float>(settings_.debug_mode);
  uniforms.frame.misc[3] = lighting_.exposure;
  std::memcpy(uniforms.frame.clear_color, settings_.clear_color,
              sizeof(uniforms.frame.clear_color));
  uniforms.frame.env_indices[0] = env_texture_.BindlessImageIndex();
  uniforms.frame.env_indices[1] = env_texture_.BindlessSamplerIndex();

  const float az = lighting_.azimuth_deg * kPi / 180.0F;
  const float el = lighting_.elevation_deg * kPi / 180.0F;
  uniforms.lighting.light_dir[0] = std::cos(el) * std::sin(az);
  uniforms.lighting.light_dir[1] = std::sin(el);
  uniforms.lighting.light_dir[2] = std::cos(el) * std::cos(az);
  uniforms.lighting.light_dir[3] = 0.0F;
  uniforms.lighting.light_color[0] = lighting_.intensity;
  uniforms.lighting.light_color[1] = lighting_.intensity;
  uniforms.lighting.light_color[2] = lighting_.intensity;
  uniforms.lighting.light_color[3] = 1.0F;
  uniforms.lighting.shadow_params[0] = settings_.shadow_enabled ? 1.0F : 0.0F;
  uniforms.lighting.env_params[0] = lighting_.env_intensity;
  // Directional shadow camera fitted to the scene fit bounds each frame
  // (light sliders move it; 8 corners transformed into light space).
  glm::mat4 light_view_proj(1.0F);
  float shadow_texel_world = 0.0F;
  if (scene_->has_bounds) {
    const glm::vec3 fit_min(scene_->fit_min[0], scene_->fit_min[1], scene_->fit_min[2]);
    const glm::vec3 fit_max(scene_->fit_max[0], scene_->fit_max[1], scene_->fit_max[2]);
    const glm::vec3 center = (fit_min + fit_max) * 0.5F;
    const glm::vec3 light_dir(uniforms.lighting.light_dir[0], uniforms.lighting.light_dir[1],
                              uniforms.lighting.light_dir[2]);
    const float radius = glm::length(fit_max - fit_min) * 0.5F;
    const glm::vec3 light_pos = center + light_dir * (radius * 2.0F + 1.0F);
    const glm::vec3 light_up =
        std::abs(light_dir.y) > 0.99F ? glm::vec3(0.0F, 0.0F, 1.0F) : glm::vec3(0.0F, 1.0F, 0.0F);
    const glm::mat4 light_view = glm::lookAtRH(light_pos, center, light_up);
    float min_x = 0.0F;
    float max_x = 0.0F;
    float min_y = 0.0F;
    float max_y = 0.0F;
    float min_z = 0.0F;
    float max_z = 0.0F;
    for (int corner = 0; corner < 8; ++corner) {
      const glm::vec3 corner_pos((corner & 1) != 0 ? fit_max.x : fit_min.x,
                                 (corner & 2) != 0 ? fit_max.y : fit_min.y,
                                 (corner & 4) != 0 ? fit_max.z : fit_min.z);
      const glm::vec4 view_pos = light_view * glm::vec4(corner_pos, 1.0F);
      if (corner == 0) {
        min_x = max_x = view_pos.x;
        min_y = max_y = view_pos.y;
        min_z = max_z = view_pos.z;
      } else {
        min_x = std::min(min_x, view_pos.x);
        max_x = std::max(max_x, view_pos.x);
        min_y = std::min(min_y, view_pos.y);
        max_y = std::max(max_y, view_pos.y);
        min_z = std::min(min_z, view_pos.z);
        max_z = std::max(max_z, view_pos.z);
      }
    }
    const float near_plane = std::max(-max_z, 0.01F);
    const float far_plane = std::max(-min_z, near_plane + 0.01F);
    glm::mat4 light_proj = glm::orthoRH_ZO(min_x, max_x, min_y, max_y, near_plane, far_plane);
    light_proj[1][1] *= -1.0F;  // Vulkan Y flip, same convention as MatPerspective
    light_view_proj = light_proj * light_view;
    shadow_texel_world = (max_x - min_x) / static_cast<float>(kShadowMapSize);
  }
  light_view_proj_ = light_view_proj;
  std::memcpy(uniforms.lighting.light_view_proj, glm::value_ptr(light_view_proj),
              sizeof(uniforms.lighting.light_view_proj));
  uniforms.lighting.shadow_params[1] = shadow_texel_world;
  uniforms.lighting.shadow_params[2] = static_cast<float>(kShadowMapSize);
  if (!frame_ubos_[slot].Write(std::as_bytes(std::span(&uniforms, 1)))) {
    vkr::log::Error("failed to write frame uniform buffer");
    return Result::kFailure;
  }
  return Result::kContinue;
}

auto Renderer::BuildWorldMatrices() const -> std::vector<glm::mat4> {
  // World matrices in node-index order (parents precede children).
  std::vector<glm::mat4> worlds(scene_->nodes.size());
  for (std::size_t i = 0; i < worlds.size(); ++i) {
    const GltfSceneNode &node = scene_->nodes[i];
    const glm::mat4 local = NodeLocalMatrix(node);
    worlds[i] = node.parent >= 0 ? worlds[static_cast<std::size_t>(node.parent)] * local : local;
  }
  return worlds;
}

void Renderer::RecordShadowPass(VkCommandBuffer cmd, const std::vector<glm::mat4> &,
                                std::uint32_t slot) {
  // Directional shadow pass (depth only): visible geometry casts, except
  // BLEND materials (glass would otherwise cast a solid shadow). The map
  // stays in GENERAL so the lighting pass can sample it via set 1.
  if (!settings_.shadow_enabled || !scene_gpu_.Ready()) {
    return;
  }
  const VkRenderingAttachmentInfo shadow_attachment =
      vkw::MakeDepthAttachment(shadow_view_.Handle(), 1.0F, VK_ATTACHMENT_LOAD_OP_CLEAR,
                               VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL);
  const VkExtent2D shadow_extent{kShadowMapSize, kShadowMapSize};
  vkw::CmdBeginRendering(device_, cmd, shadow_extent, {}, &shadow_attachment);
  vkw::CmdSetViewportScissor(device_, cmd, shadow_extent);
  vkw::CmdBindPipeline(
      device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
      settings_.indirect_draw ? pipelines_.Shadow() : pipelines_.ShadowInstanced());
  vkw::CmdBindVertexBuffer(device_, cmd, 0, scene_gpu_.VertexBuffer().Handle(), 0);
  vkw::CmdBindIndexBuffer(device_, cmd, scene_gpu_.IndexBuffer().Handle(), 0,
                          scene_gpu_.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);
  BindAllSets(cmd, slot);
  // Shadow casters are the opaque draw categories (instance prefix
  // [0, transparent base)), light-frustum filtered in WriteDrawBuffers.
  if (settings_.indirect_draw) {
    if (draw_shadow_visible_count_ > 0) {
      device_->vkCmdDrawIndexedIndirect(cmd, arg_buffers_[slot][kShadowArgIndex].Handle(), 0,
                                        draw_shadow_visible_count_,
                                        sizeof(VkDrawIndexedIndirectCommand));
    }
  } else {
    const std::uint32_t shadow_count =
        draw_category_bases_[static_cast<std::uint32_t>(DrawCategory::kTransparent)];
    for (std::uint32_t i = 0; i < shadow_count; ++i) {
      const DrawItem &item = draw_items_[i];
      if (!item.shadow_visible) {
        continue;
      }
      vkw::CmdBindVertexBuffer(device_, cmd, 1, instance_buffers_[slot].Handle(),
                               static_cast<VkDeviceSize>(i * sizeof(InstanceData)));
      vkw::CmdDrawIndexed(device_, cmd, item.index_count, 1, item.first_index, 0, 0);
    }
  }
  vkw::CmdEndRendering(device_, cmd);
  // Depth writes in the shadow pass must be visible to the fragment-stage
  // shadow-map sampling in the lighting pass (same command buffer).
  vkw::CmdImageBarrier(device_, cmd, shadow_image_.Handle(), VK_IMAGE_ASPECT_DEPTH_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, vkw::stage::kAllGraphics,
                       vkw::access::kDepthStencilAttachmentWrite | vkw::access::kMemoryWrite,
                       vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
}

void Renderer::RecordGBufferPass(VkCommandBuffer cmd, const std::vector<glm::mat4> &,
                                 std::uint32_t slot) {
  // Opaque + alpha-tested geometry writes the GBuffer MRTs and depth;
  // BLEND materials are drawn forward into HDR after lighting. The pass
  // always records (clearing the GBuffer) so a failed scene upload degrades
  // to the clear color instead of stale attachments.
  VkClearValue id_clear{};
  id_clear.color.uint32[0] = 0;
  const std::array<VkRenderingAttachmentInfo, kGBufferCount> attachments = {
      vkw::MakeColorAttachment(gbuffer_views_[0].Handle(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 0.0F)),
      vkw::MakeColorAttachment(gbuffer_views_[1].Handle(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 0.0F)),
      vkw::MakeColorAttachment(gbuffer_views_[2].Handle(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 0.0F)),
      vkw::MakeColorAttachment(gbuffer_views_[3].Handle(), id_clear),
  };
  const VkRenderingAttachmentInfo depth_attachment =
      vkw::MakeDepthAttachment(depth_view_.Handle(), 1.0F, VK_ATTACHMENT_LOAD_OP_CLEAR,
                               VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL);
  vkw::CmdBeginRendering(device_, cmd, swapchain_.Extent(), attachments, &depth_attachment);
  vkw::CmdSetViewportScissor(device_, cmd, swapchain_.Extent());
  BindAllSets(cmd, slot);
  // Guarded so a failed runtime reload (null buffers) degrades to a clear
  // screen instead of invalid binds.
  if (scene_gpu_.Ready()) {
    vkw::CmdBindVertexBuffer(device_, cmd, 0, scene_gpu_.VertexBuffer().Handle(), 0);
    vkw::CmdBindIndexBuffer(device_, cmd, scene_gpu_.IndexBuffer().Handle(), 0,
                            scene_gpu_.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);
  }

  // Draw-list driven: items are grouped by category in instance order.
  // (Draw-call/triangle stats are counted in BuildDrawList.)
  if (scene_gpu_.Ready()) {
    if (settings_.indirect_draw) {
      for (std::uint32_t category_index = 0;
           category_index < static_cast<std::uint32_t>(DrawCategory::kTransparent);
           ++category_index) {
        const std::uint32_t count = draw_visible_counts_[category_index];
        if (count == 0) {
          continue;
        }
        const auto category = static_cast<DrawCategory>(category_index);
        vkw::CmdBindPipeline(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                             CategoryPipeline(category));
        device_->vkCmdDrawIndexedIndirect(cmd, arg_buffers_[slot][category_index].Handle(), 0,
                                          count, sizeof(VkDrawIndexedIndirectCommand));
      }
    } else {
      const std::uint32_t opaque_end =
          draw_category_bases_[static_cast<std::uint32_t>(DrawCategory::kTransparent)];
      VkPipeline bound_pipeline = VK_NULL_HANDLE;
      for (std::uint32_t i = 0; i < opaque_end; ++i) {
        const DrawItem &item = draw_items_[i];
        if (!item.camera_visible) {
          continue;
        }
        const VkPipeline pipeline = CategoryPipeline(item.category);
        if (pipeline != bound_pipeline) {
          vkw::CmdBindPipeline(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
          bound_pipeline = pipeline;
        }
        vkw::CmdBindVertexBuffer(device_, cmd, 1, instance_buffers_[slot].Handle(),
                                 static_cast<VkDeviceSize>(i * sizeof(InstanceData)));
        vkw::CmdDrawIndexed(device_, cmd, item.index_count, 1, item.first_index, 0, 0);
      }
    }
  }
  vkw::CmdEndRendering(device_, cmd);

  // GBuffer/depth writes must be visible to the lighting pass's texelFetch
  // sampling (same command buffer; all images stay in GENERAL).
  for (const vkw::Image &image : gbuffer_images_) {
    vkw::CmdImageBarrier(device_, cmd, image.Handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                         vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
  }
  vkw::CmdImageBarrier(device_, cmd, depth_image_.Handle(), VK_IMAGE_ASPECT_DEPTH_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, vkw::stage::kAllGraphics,
                       vkw::access::kDepthStencilAttachmentWrite | vkw::access::kMemoryWrite,
                       vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
}

void Renderer::RecordLightingPass(VkCommandBuffer cmd, std::uint32_t slot) {
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(hdr_view_.Handle(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F)),
  };
  vkw::CmdBeginRendering(device_, cmd, swapchain_.Extent(), attachments);
  vkw::CmdSetViewportScissor(device_, cmd, swapchain_.Extent());
  BindAllSets(cmd, slot);
  vkw::CmdBindPipeline(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Lighting());
  vkw::CmdDraw(device_, cmd, 3, 1, 0, 0);
  vkw::CmdEndRendering(device_, cmd);

  // HDR attachment writes feed the transparency pass's attachment reads;
  // the depth texelFetch reads must complete before depth tests against the
  // same image in that pass.
  vkw::CmdImageBarrier(device_, cmd, hdr_image_.Handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                       vkw::stage::kAllGraphics, vkw::access::kColorAttachmentWrite);
  vkw::CmdImageBarrier(device_, cmd, depth_image_.Handle(), VK_IMAGE_ASPECT_DEPTH_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead,
                       vkw::stage::kAllGraphics, vkw::access::kDepthStencilAttachmentRead);
}

void Renderer::RecordTransparencyPass(VkCommandBuffer cmd, const std::vector<glm::mat4> &worlds,
                                      std::uint32_t slot) {
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(hdr_view_.Handle(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F),
                               VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                               VK_IMAGE_LAYOUT_GENERAL),
  };
  const VkRenderingAttachmentInfo depth_attachment =
      vkw::MakeDepthAttachment(depth_view_.Handle(), 1.0F, VK_ATTACHMENT_LOAD_OP_LOAD,
                               VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_GENERAL);
  vkw::CmdBeginRendering(device_, cmd, swapchain_.Extent(), attachments, &depth_attachment);
  vkw::CmdSetViewportScissor(device_, cmd, swapchain_.Extent());
  BindAllSets(cmd, slot);
  if (scene_gpu_.Ready()) {
    vkw::CmdBindVertexBuffer(device_, cmd, 0, scene_gpu_.VertexBuffer().Handle(), 0);
    vkw::CmdBindIndexBuffer(device_, cmd, scene_gpu_.IndexBuffer().Handle(), 0,
                            scene_gpu_.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);
  }

  // Transparent draws come from the draw list's transparent category.
  if (scene_gpu_.Ready()) {
    const std::uint32_t category_index = static_cast<std::uint32_t>(DrawCategory::kTransparent);
    const std::uint32_t begin = draw_category_bases_[category_index];
    const std::uint32_t count = draw_visible_counts_[category_index];
    if (settings_.indirect_draw) {
      if (count > 0) {
        vkw::CmdBindPipeline(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                             pipelines_.Transparent());
        device_->vkCmdDrawIndexedIndirect(cmd, arg_buffers_[slot][category_index].Handle(), 0,
                                          count, sizeof(VkDrawIndexedIndirectCommand));
      }
    } else if (count > 0) {
      vkw::CmdBindPipeline(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                           pipelines_.TransparentInstanced());
      for (std::uint32_t i = begin; i < begin + draw_category_counts_[category_index]; ++i) {
        const DrawItem &item = draw_items_[i];
        if (!item.camera_visible) {
          continue;
        }
        vkw::CmdBindVertexBuffer(device_, cmd, 1, instance_buffers_[slot].Handle(),
                                 static_cast<VkDeviceSize>(i * sizeof(InstanceData)));
        vkw::CmdDrawIndexed(device_, cmd, item.index_count, 1, item.first_index, 0, 0);
      }
    }
  }

  // Selection highlight: orange wireframe over the selected subtree.
  if (ui_.SelectedNode() >= 0
      && static_cast<std::size_t>(ui_.SelectedNode()) < scene_->nodes.size()) {
    bool chain_visible = true;
    for (std::int32_t n = ui_.SelectedNode(); n >= 0;
         n = scene_->nodes[static_cast<std::size_t>(n)].parent) {
      if (!scene_->nodes[static_cast<std::size_t>(n)].visible) {
        chain_visible = false;
      }
    }
    if (chain_visible) {
      vkw::CmdBindPipeline(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Highlight());
      std::function<void(std::int32_t)> highlight_subtree = [&](std::int32_t node_index) {
        const GltfSceneNode &node = scene_->nodes[static_cast<std::size_t>(node_index)];
        if (!node.visible) {
          return;
        }
        if (node.mesh >= 0 && static_cast<std::size_t>(node.mesh) < scene_->meshes.size()) {
          const glm::mat4 &world = worlds[static_cast<std::size_t>(node_index)];
          const PushConstants push = MakePushConstants(world, 0);
          vkw::CmdPushConstants(device_, cmd, pipelines_.Layout().Handle(),
                                VK_SHADER_STAGE_VERTEX_BIT, push);
          for (const GltfMeshPrimitive &primitive :
               scene_->meshes[static_cast<std::size_t>(node.mesh)].primitives) {
            vkw::CmdDrawIndexed(device_, cmd, primitive.index_count, 1, primitive.first_index, 0,
                                0);
          }
        }
        for (const std::int32_t child : node.children) {
          highlight_subtree(child);
        }
      };
      highlight_subtree(ui_.SelectedNode());
    }
  }
  vkw::CmdEndRendering(device_, cmd);

  // HDR writes must be visible to the tonemap pass's texelFetch reads.
  vkw::CmdImageBarrier(device_, cmd, hdr_image_.Handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                       vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
}

void Renderer::RecordTonemapPass(VkCommandBuffer cmd, std::uint32_t slot) {
  vkw::CmdTransitionSwapchainToGeneral(device_, cmd, swapchain_.Image());
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(swapchain_.ImageView(),
                               vkw::ClearColor(settings_.clear_color[0], settings_.clear_color[1],
                                               settings_.clear_color[2], settings_.clear_color[3])),
  };
  vkw::CmdBeginRendering(device_, cmd, swapchain_.Extent(), attachments);
  vkw::CmdSetViewportScissor(device_, cmd, swapchain_.Extent());
  BindAllSets(cmd, slot);
  vkw::CmdBindPipeline(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.Tonemap());
  vkw::CmdDraw(device_, cmd, 3, 1, 0, 0);
  vkw::CmdEndRendering(device_, cmd);
}

void Renderer::RecordUiPass(VkCommandBuffer cmd) {
  if (!ui_.Visible() || !ui_.Initialized()) {
    return;
  }
  const std::array<VkRenderingAttachmentInfo, 1> ui_attachments = {
      vkw::MakeColorAttachment(swapchain_.ImageView(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F),
                               VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                               VK_IMAGE_LAYOUT_GENERAL),
  };
  vkw::CmdBeginRendering(device_, cmd, swapchain_.Extent(), ui_attachments);
  vkw::CmdSetViewportScissor(device_, cmd, swapchain_.Extent());
  ImGui_ImplVulkan_RenderDrawData(DebugUi::DrawData(), cmd);
  vkw::CmdEndRendering(device_, cmd);
}

void Renderer::RecordCaptureCopy(VkCommandBuffer cmd, std::optional<vkw::Buffer> &capture_buffer) {
  // One-shot readback for the UI/CLI screenshot capture: copy the
  // still-GENERAL swapchain image before it transitions to PRESENT.
  const VkFormat format = swapchain_.Format();
  const bool bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;
  const bool rgba = format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_R8G8B8A8_UNORM;
  if (!bgra && !rgba) {
    return;
  }
  const VkDeviceSize capture_bytes =
      static_cast<VkDeviceSize>(swapchain_.Extent().width) * swapchain_.Extent().height * 4U;
  capture_buffer =
      allocator_.CreateBuffer(HostBufferDesc(capture_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT));
  if (capture_buffer && *capture_buffer) {
    const VkBufferImageCopy region{
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageOffset = {0, 0, 0},
        .imageExtent = {swapchain_.Extent().width, swapchain_.Extent().height, 1},
    };
    vkw::CmdCopyImageToBuffer(device_, cmd, swapchain_.Image(), VK_IMAGE_LAYOUT_GENERAL,
                              capture_buffer->Handle(), region);
  }
}

void Renderer::FinishCapture(std::optional<vkw::Buffer> &capture_buffer) {
  if (!capture_buffer.has_value()) {
    return;
  }
  // One-shot readback: stall for the copy, then dump PPM (channel order
  // depends on the swapchain format). The flag clears so the UI button
  // re-arms for the next capture.
  device_->vkDeviceWaitIdle(device_.Handle());
  const VkFormat format = swapchain_.Format();
  const bool bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;
  if (capture_buffer->Mapped() != nullptr) {
    const std::uint32_t width = swapchain_.Extent().width;
    const std::uint32_t height = swapchain_.Extent().height;
    const auto *pixels = static_cast<const std::uint8_t *>(capture_buffer->Mapped());
    // Strip alpha (and swap R/B for BGRA) into packed RGB for PPM.
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3U);
    for (std::uint32_t i = 0; i < width * height; ++i) {
      const std::uint8_t *pixel = pixels + static_cast<std::size_t>(i) * 4U;
      std::uint8_t *out = &rgb[static_cast<std::size_t>(i) * 3U];
      out[0] = bgra ? pixel[2] : pixel[0];
      out[1] = pixel[1];
      out[2] = bgra ? pixel[0] : pixel[2];
    }
    const std::string file_name = "screenshot_ui_" + std::to_string(capture_sequence_++) + ".ppm";
    if (std::FILE *file = std::fopen(file_name.c_str(), "wb")) {
      std::fprintf(file, "P6\n%u %u\n255\n", width, height);
      std::fwrite(rgb.data(), 1, rgb.size(), file);
      std::fclose(file);
      std::printf("saved UI screenshot %s (%ux%u)\n", file_name.c_str(), width, height);
    } else {
      vkr::log::Error("failed to write screenshot '{}'", file_name);
    }
  }
  settings_.capture_screenshot = false;
}

auto Renderer::RecreateSwapchain(VkExtent2D extent) -> bool {
  device_->vkDeviceWaitIdle(device_.Handle());
  if (swapchain_.Recreate(extent, settings_.vsync) != VK_SUCCESS) {
    return false;
  }
  if (!CreateDeferredTargets(swapchain_.Extent())) {
    return false;
  }
  UpdatePassSet();
  if (!CreateTimestampPool()) {
    return false;
  }
  frame_sync_.Shutdown();
  if (frame_sync_.Init(device_, swapchain_.FramesInFlight()) != VK_SUCCESS) {
    return false;
  }
  return EnsureFrameResources(swapchain_.FramesInFlight());
}

auto Renderer::RenderFrame() -> Result {
  const auto frame_start = std::chrono::steady_clock::now();
  int pixel_width = 0;
  int pixel_height = 0;
  if (!SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height)) {
    vkr::log::Error("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
    return Result::kFailure;
  }
  if (pixel_width <= 0 || pixel_height <= 0) {
    SDL_Delay(10);
    return Result::kContinue;
  }

  const VkExtent2D extent{
      .width = static_cast<std::uint32_t>(pixel_width),
      .height = static_cast<std::uint32_t>(pixel_height),
  };
  if (settings_.vsync != swapchain_.VSync()) {
    swapchain_.RequestRebuild();
  }
  if (swapchain_.NeedRebuild() || extent.width != swapchain_.Extent().width
      || extent.height != swapchain_.Extent().height) {
    if (!RecreateSwapchain(extent)) {
      return Result::kFailure;
    }
  }

  const auto slot = swapchain_.FrameResourceIndex();
  const auto signal_value = frame_sync_.BeginFrame(slot);
  if (signal_value == 0) {
    return Result::kFailure;
  }
  // The slot's previous submission just completed, so its pass timestamps
  // are readable now (they feed this frame's Perf window).
  UpdatePassTimings(slot);

  const auto acquire_result = swapchain_.AcquireNextImage();
  if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
    return Result::kContinue;
  }
  if (acquire_result != VK_SUCCESS && acquire_result != VK_SUBOPTIMAL_KHR) {
    vkr::log::Error("acquire next image failed ({})", vkw::VkResultName(acquire_result));
    return Result::kFailure;
  }

  // Frame/camera/lighting uniforms for this frame slot (BeginFrame waited
  // for the slot's previous submission, so overwriting the UBO is safe).
  if (PrepareFrameUniforms(slot) == Result::kFailure) {
    return Result::kFailure;
  }

  if (ui_.Visible() && ui_.Initialized()) {
    // Poll the display content scale so moving the window between monitors
    // (or changing OS scaling) rescales the UI immediately.
    ui_.PollDisplayScale(window_);
    ui_.BeginFrame();
    const FrameStats stats{.frame_ms = frame_ms_ema_,
                           .last_frame_ms = last_frame_ms_,
                           .frames_presented = frames_presented_,
                           .draw_calls = last_draw_calls_,
                           .triangles = last_triangles_};
    UiContext ui_context{.scene = scene_.get(),
                         .camera = &camera_.State(),
                         .lighting = &lighting_,
                         .settings = &settings_,
                         .animation = &animation_.State(),
                         .stats = &stats,
                         .pass_timings = &pass_timings_,
                         .wireframe_available = pipelines_.WireframeAvailable(),
                         .on_reset_view = [this]() { camera_.ResetView(); },
                         .on_frame_model =
                             [this]() {
                               const float aspect =
                                   swapchain_.Extent().height > 0
                                       ? static_cast<float>(swapchain_.Extent().width)
                                             / static_cast<float>(swapchain_.Extent().height)
                                       : 1.0F;
                               camera_.FrameModel(*scene_, aspect);
                             },
                         .on_set_camera_mode = [this](CameraMode mode) { camera_.SetMode(mode); }};
    ui_.Build(ui_context);
    ui_.EndFrame();
  }

  // Computed after the UI build so same-frame inspector edits apply
  // immediately.
  const std::vector<glm::mat4> worlds = BuildWorldMatrices();
  {
    const float aspect = extent.height > 0
                             ? static_cast<float>(extent.width) / static_cast<float>(extent.height)
                             : 1.0F;
    camera_frustum_ =
        Frustum::FromViewProj(camera_.ProjectionMatrix(aspect) * camera_.ViewMatrix());
    light_frustum_ = Frustum::FromViewProj(light_view_proj_);
  }
  BuildDrawList(worlds);
  if (!WriteDrawBuffers(slot)) {
    return Result::kFailure;
  }

  const VkCommandBuffer cmd = command_buffers_[slot];
  std::optional<vkw::Buffer> capture_buffer;  // set below when a capture is requested
  VKW_ASSERT(device_->vkResetCommandBuffer(cmd, 0) == VK_SUCCESS);
  const VkCommandBufferBeginInfo begin_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
  };
  VKW_ASSERT(device_->vkBeginCommandBuffer(cmd, &begin_info) == VK_SUCCESS);

  if (timestamp_pool_ != VK_NULL_HANDLE) {
    device_->vkCmdResetQueryPool(cmd, timestamp_pool_, slot * kPassTimestampCount,
                                 kPassTimestampCount);
  }
  WritePassTimestamp(cmd, slot, 0);
  RecordShadowPass(cmd, worlds, slot);
  WritePassTimestamp(cmd, slot, 1);
  RecordGBufferPass(cmd, worlds, slot);
  WritePassTimestamp(cmd, slot, 2);
  RecordLightingPass(cmd, slot);
  WritePassTimestamp(cmd, slot, 3);
  RecordTransparencyPass(cmd, worlds, slot);
  WritePassTimestamp(cmd, slot, 4);
  RecordTonemapPass(cmd, slot);
  WritePassTimestamp(cmd, slot, 5);
  RecordUiPass(cmd);
  if (settings_.capture_screenshot) {
    RecordCaptureCopy(cmd, capture_buffer);
  }
  WritePassTimestamp(cmd, slot, 6);
  vkw::CmdTransitionSwapchainToPresent(device_, cmd, swapchain_.Image());
  VKW_ASSERT(device_->vkEndCommandBuffer(cmd) == VK_SUCCESS);

  const VkSemaphoreSubmitInfo wait_info{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = swapchain_.AcquireSemaphore(),
      .stageMask = vkw::stage::kColorAttachmentOutput,
  };
  const VkSemaphoreSubmitInfo render_done_info{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = swapchain_.PresentSemaphore(),
      .stageMask = vkw::stage::kAllCommands,
  };
  const VkCommandBufferSubmitInfo cmd_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
      .commandBuffer = cmd,
  };
  if (frame_sync_.Submit(slot, signal_value, device_.GraphicsQueue(), std::span(&wait_info, 1),
                         std::span(&cmd_info, 1), std::span(&render_done_info, 1))
      != VK_SUCCESS) {
    return Result::kFailure;
  }

  const auto present_result = swapchain_.Present();
  if (present_result == VK_ERROR_OUT_OF_DATE_KHR) {
    return Result::kContinue;
  }
  if (present_result != VK_SUCCESS && present_result != VK_SUBOPTIMAL_KHR) {
    vkr::log::Error("present failed ({})", vkw::VkResultName(present_result));
    return Result::kFailure;
  }

  ++frames_presented_;
  const double frame_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frame_start)
          .count();
  frame_ms_ema_ = frame_ms_ema_ == 0.0 ? frame_ms : frame_ms_ema_ * 0.9 + frame_ms * 0.1;
  last_frame_ms_ = static_cast<float>(frame_ms);
  FinishCapture(capture_buffer);
  if (max_frames_ > 0 && frames_presented_ >= static_cast<std::uint64_t>(max_frames_)) {
    return Result::kSuccess;
  }
  return Result::kContinue;
}

auto Renderer::Init(int argc, char **argv) -> Result {
  ParseArgs(argc, argv);
  if (model_path_.empty()) {
    model_path_ = default_model_path_;
  }
  if (model_path_.empty()) {
    std::fprintf(stderr,
                 "usage: vk_renderer --model <scene.gltf|scene.glb> [--frames N] "
                 "[--no-ui] [--fps] [--screenshot ...]\n");
    return Result::kFailure;
  }
  scene_ = LoadGltfScene(model_path_);
  if (scene_ == nullptr) {
    return Result::kFailure;
  }

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    vkr::log::Error("SDL_Init(SDL_INIT_VIDEO) failed: {}", SDL_GetError());
    return Result::kFailure;
  }
  // SDL_WINDOW_HIGH_PIXEL_DENSITY makes the framebuffer match physical
  // pixels on scaled displays (Windows DPI / Android density); portable
  // across SDL targets, unlike Win32-specific DPI APIs.
  window_ =
      SDL_CreateWindow("vk-renderer", 1280, 720,
                       SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  if (window_ == nullptr) {
    vkr::log::Error("SDL_CreateWindow failed: {}", SDL_GetError());
    return Result::kFailure;
  }

  Uint32 extension_count = 0;
  const char *const *extensions = SDL_Vulkan_GetInstanceExtensions(&extension_count);
  if (extensions == nullptr) {
    vkr::log::Error("SDL_Vulkan_GetInstanceExtensions failed: {}", SDL_GetError());
    return Result::kFailure;
  }

  vkw::InstanceCreateInfo inst_info{
      .app_name = "vk_renderer",
      .instance_extensions = std::span(extensions, extension_count),
      .diagnostic_sink = {.callback = &vkr::log::FrameworkDiagnostic, .user_data = nullptr},
  };
  if (!screenshot_.Configure(inst_info)) {
    return Result::kFailure;
  }
  if (instance_.Init(inst_info) != VK_SUCCESS) {
    return Result::kFailure;
  }

  constexpr std::array<const char *, 1> kDeviceExtensions = {
      VK_KHR_SWAPCHAIN_EXTENSION_NAME,
  };
  if (device_.Init(instance_, vkw::DeviceCreateInfo{.device_extensions = kDeviceExtensions})
      != VK_SUCCESS) {
    return Result::kFailure;
  }
  // The deferred renderer is built on bindless descriptor arrays (set 2).
  if (!device_.DescriptorIndexingSupported()) {
    vkr::log::Error("device lacks descriptor indexing support required for bindless rendering");
    return Result::kFailure;
  }

  if (!SDL_Vulkan_CreateSurface(window_, instance_.Handle(), nullptr, &surface_)) {
    vkr::log::Error("SDL_Vulkan_CreateSurface failed: {}", SDL_GetError());
    return Result::kFailure;
  }

  if (allocator_.Init(device_) != VK_SUCCESS) {
    return Result::kFailure;
  }
  if (uploader_.Init(device_, device_.GraphicsQueue()) != VK_SUCCESS) {
    return Result::kFailure;
  }

  int pixel_width = 0;
  int pixel_height = 0;
  if (!SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height) || pixel_width <= 0
      || pixel_height <= 0) {
    vkr::log::Error("invalid window pixel size {}x{}", pixel_width, pixel_height);
    return Result::kFailure;
  }
  const VkExtent2D initial_extent{
      .width = static_cast<std::uint32_t>(pixel_width),
      .height = static_cast<std::uint32_t>(pixel_height),
  };
  if (!CreateGraphicsResources(initial_extent)) {
    return Result::kFailure;
  }
  if (!ui_.Init(window_, device_, swapchain_.Format(), swapchain_.ImageCount())) {
    return Result::kFailure;
  }
  camera_.InitFromScene(*scene_);
  if (start_fps_) {
    camera_.SetMode(CameraMode::kFps);
  }
  animation_.Load(*scene_, anim_start_time_);
  initialized_ = true;
  return Result::kContinue;
}

auto Renderer::Iterate() -> Result {
  if (!initialized_) {
    return Result::kFailure;
  }
  const std::uint64_t now_ns = SDL_GetTicksNS();
  const double delta_seconds =
      last_ticks_ns_ == 0 ? 0.0 : std::min((now_ns - last_ticks_ns_) / 1e9, 0.1);
  last_ticks_ns_ = now_ns;
  elapsed_seconds_ += delta_seconds;
  camera_.UpdateFpsMovement(delta_seconds);
  animation_.Update(delta_seconds, *scene_);
  if (settings_.auto_rotate && camera_.Mode() == CameraMode::kOrbit && !mouse_orbiting_) {
    camera_.RotateAzimuth(settings_.rotate_speed * kPi / 180.0F
                          * static_cast<float>(delta_seconds));
  }
  return RenderFrame();
}

auto Renderer::HandleEvent(const SDL_Event &event) -> Result {
  ui_.ProcessEvent(event);
  const bool want_capture_mouse = ui_.WantCaptureMouse();
  const bool want_capture_keyboard = ui_.WantCaptureKeyboard();
  // Physical-scancode movement keys (layout independent); releases always
  // clear so a key captured mid-press by the UI cannot stick.
  const auto set_move_key = [this](SDL_Scancode scancode, bool down) {
    MoveKey move_key;
    switch (scancode) {
      case SDL_SCANCODE_W:
        move_key = MoveKey::kForward;
        break;
      case SDL_SCANCODE_S:
        move_key = MoveKey::kBack;
        break;
      case SDL_SCANCODE_A:
        move_key = MoveKey::kLeft;
        break;
      case SDL_SCANCODE_D:
        move_key = MoveKey::kRight;
        break;
      case SDL_SCANCODE_Q:
        move_key = MoveKey::kDown;
        break;
      case SDL_SCANCODE_E:
        move_key = MoveKey::kUp;
        break;
      case SDL_SCANCODE_LSHIFT:
      case SDL_SCANCODE_RSHIFT:
        move_key = MoveKey::kFast;
        break;
      default:
        return;
    }
    camera_.SetMoveKey(move_key, down);
  };
  switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      return Result::kSuccess;
    case SDL_EVENT_KEY_DOWN:
      if (event.key.key == SDLK_ESCAPE) {
        return Result::kSuccess;
      }
      if (event.key.key == SDLK_F1) {
        ui_.ToggleVisible();
      }
      if (!event.key.repeat && !want_capture_keyboard) {
        if (event.key.scancode == SDL_SCANCODE_C) {
          camera_.SetMode(camera_.Mode() == CameraMode::kOrbit ? CameraMode::kFps
                                                               : CameraMode::kOrbit);
        } else {
          set_move_key(event.key.scancode, true);
        }
      }
      break;
    case SDL_EVENT_KEY_UP:
      set_move_key(event.key.scancode, false);
      break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      camera_.ClearMoveKeys();
      mouse_orbiting_ = false;
      mouse_panning_ = false;
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      if (!want_capture_mouse) {
        if (event.button.button == SDL_BUTTON_LEFT) {
          mouse_orbiting_ = true;
        } else if (event.button.button == SDL_BUTTON_RIGHT) {
          mouse_panning_ = true;
        }
      }
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (event.button.button == SDL_BUTTON_LEFT) {
        mouse_orbiting_ = false;
      } else if (event.button.button == SDL_BUTTON_RIGHT) {
        mouse_panning_ = false;
      }
      break;
    case SDL_EVENT_MOUSE_MOTION:
      if (camera_.Mode() == CameraMode::kOrbit) {
        if (!want_capture_mouse && mouse_orbiting_) {
          camera_.Orbit(event.motion.xrel, event.motion.yrel);
        }
        if (!want_capture_mouse && mouse_panning_) {
          camera_.Pan(event.motion.xrel, event.motion.yrel);
        }
      } else if (!want_capture_mouse && (mouse_orbiting_ || mouse_panning_)) {
        camera_.Look(event.motion.xrel, event.motion.yrel);
      }
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      if (!want_capture_mouse) {
        camera_.Zoom(event.wheel.y);
      }
      break;
    case SDL_EVENT_DROP_FILE:
      if (event.drop.data != nullptr) {
        // SDL3 drop strings are temporary-linked memory owned by SDL: copy
        // the path immediately (never free it here).
        LoadModel(std::string(event.drop.data));
      }
      break;
    default:
      break;
  }
  return Result::kContinue;
}

void Renderer::Shutdown(bool success) {
  if (success && initialized_) {
    std::printf("presented %llu frames\n", static_cast<unsigned long long>(frames_presented_));
  }
  initialized_ = false;

  if (device_) {
    device_->vkDeviceWaitIdle(device_.Handle());
  }
  ui_.Shutdown(device_);
  scene_gpu_.Shutdown(bindless_);
  frame_sets_.clear();
  instance_buffers_.clear();
  arg_buffers_.clear();
  pass_set_.Reset();
  bindless_.Shutdown();
  frame_ubos_.clear();
  env_texture_ = GpuTexture{};
  pipelines_.Shutdown();
  if (timestamp_pool_ != VK_NULL_HANDLE && device_) {
    device_->vkDestroyQueryPool(device_.Handle(), timestamp_pool_, nullptr);
    timestamp_pool_ = VK_NULL_HANDLE;
  }
  descriptor_pool_.Reset();
  frame_layout_.Reset();
  pass_layout_.Reset();
  material_layout_.Reset();
  hdr_view_.Reset();
  hdr_image_.Reset();
  for (std::size_t i = 0; i < kGBufferCount; ++i) {
    gbuffer_views_[i].Reset();
    gbuffer_images_[i].Reset();
  }
  depth_view_.Reset();
  depth_image_.Reset();
  shadow_sampler_.Reset();
  shadow_view_.Reset();
  shadow_image_.Reset();
  command_buffers_.clear();
  pools_.clear();
  frame_sync_.Shutdown();
  uploader_.Shutdown();
  allocator_.Shutdown();
  swapchain_.Shutdown();
  if (surface_ != VK_NULL_HANDLE) {
    if (instance_) {
      SDL_Vulkan_DestroySurface(instance_.Handle(), surface_, nullptr);
    }
    surface_ = VK_NULL_HANDLE;
  }
  device_.Shutdown();
  instance_.Shutdown();
  if (window_ != nullptr) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
  }
}

}  // namespace vkr
