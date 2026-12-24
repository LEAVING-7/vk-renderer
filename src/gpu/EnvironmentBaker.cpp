#include "gpu/EnvironmentBaker.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <vector>

#include "asset/EnvironmentBaker.hpp"
#include "bake_dfg_frag_spv.h"
#include "bake_irradiance_frag_spv.h"
#include "bake_prefilter_frag_spv.h"
#include "core/GpuCommon.hpp"
#include "core/Log.hpp"
#include "fullscreen_vert_spv.h"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

#include <volk.h>

#include <glm/glm.hpp>

namespace vkr {
namespace {

constexpr std::uint32_t kPrefilterSize = 128;
constexpr std::uint32_t kIrradianceSize = 32;
constexpr std::uint32_t kDfgSize = 128;

auto MakeCubeImageInfo(VkFormat format, std::uint32_t size, std::uint32_t mip_levels)
    -> VkImageCreateInfo {
  return VkImageCreateInfo{
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = format,
      .extent = {size, size, 1},
      .mipLevels = mip_levels,
      .arrayLayers = 6,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
  };
}

struct BakePush {
  glm::vec4 params;
};

static_assert(sizeof(BakePush) == 16);

auto MakeFaceView(vkw::Allocator &allocator, const vkw::Image &image, VkFormat format,
                  std::uint32_t mip, std::uint32_t face) -> vkw::ImageView {
  const VkImageViewCreateInfo info{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image.Handle(),
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = format,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, face, 1},
  };
  return allocator.CreateImageView(info);
}

}  // namespace

EnvironmentBaker::~EnvironmentBaker() { ResetGpu(); }

void EnvironmentBaker::ResetGpu() {
  prefiltered_view_.Reset();
  prefiltered_image_.Reset();
  prefiltered_sampler_.Reset();
  irradiance_view_.Reset();
  irradiance_image_.Reset();
  irradiance_sampler_.Reset();
  dfg_view_.Reset();
  dfg_image_.Reset();
  dfg_sampler_.Reset();
  indices_ = EnvironmentIndices{};
}

auto EnvironmentBaker::Bake(const vkw::Device &device, vkw::Allocator &allocator,
                            vkw::Uploader &uploader, BindlessResources &bindless) -> bool {
  Shutdown(bindless);
  const EnvironmentData data = BuildEnvironmentData();
  if (data.equirect.owned_pixels.empty() || data.equirect.width == 0 || data.equirect.height == 0) {
    vkr::log::Error("failed to generate procedural environment data");
    return false;
  }

  // 1. Upload the equirectangular source and wait before baking from it.
  vkw::Image equirect_image = allocator.CreateImage(
      vkw::MakeImageCreateInfo2D(data.equirect.format, {data.equirect.width, data.equirect.height},
                                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
  vkw::ImageView equirect_view = allocator.CreateImageView(vkw::MakeImageViewCreateInfo2D(
      equirect_image.Handle(), data.equirect.format, VK_IMAGE_ASPECT_COLOR_BIT));
  const VkSamplerCreateInfo equirect_sampler_info{
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_LINEAR,
      .minFilter = VK_FILTER_LINEAR,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .minLod = 0.0F,
      .maxLod = 0.0F,
  };
  vkw::Sampler equirect_sampler = allocator.CreateSampler(equirect_sampler_info);
  if (!equirect_image || !equirect_view || !equirect_sampler) {
    vkr::log::Error("failed to create environment source texture");
    return false;
  }
  if (uploader.UploadImageData(
          allocator, equirect_image, {data.equirect.width, data.equirect.height},
          std::span<const std::byte>(data.equirect.owned_pixels), VK_IMAGE_LAYOUT_GENERAL)
      != VK_SUCCESS) {
    vkr::log::Error("failed to upload environment source texture");
    return false;
  }
  std::uint64_t upload_value = 0;
  if (uploader.Flush(upload_value) != VK_SUCCESS || uploader.Wait(upload_value) != VK_SUCCESS) {
    vkr::log::Error("failed to wait for environment source upload");
    return false;
  }

  // 2. Create persistent IBL targets.
  constexpr std::uint32_t kPrefilterMips = 6;
  prefiltered_image_ =
      allocator.CreateImage(MakeCubeImageInfo(kHdrFormat, kPrefilterSize, kPrefilterMips));
  irradiance_image_ = allocator.CreateImage(MakeCubeImageInfo(kHdrFormat, kIrradianceSize, 1));
  dfg_image_ = allocator.CreateImage(
      vkw::MakeImageCreateInfo2D(kHdrFormat, {kDfgSize, kDfgSize},
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT));
  if (!prefiltered_image_ || !irradiance_image_ || !dfg_image_) {
    vkr::log::Error("failed to create environment IBL images");
    ResetGpu();
    return false;
  }
  const auto make_cube_view = [&device](const vkw::Image &image, std::uint32_t mips) {
    const VkImageViewCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image.Handle(),
        .viewType = VK_IMAGE_VIEW_TYPE_CUBE,
        .format = kHdrFormat,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 6},
    };
    (void)device;
    return info;
  };
  const VkImageViewCreateInfo prefiltered_view_info =
      make_cube_view(prefiltered_image_, kPrefilterMips);
  prefiltered_view_ = allocator.CreateImageView(prefiltered_view_info);
  irradiance_view_ = allocator.CreateImageView(make_cube_view(irradiance_image_, 1));
  dfg_view_ = allocator.CreateImageView(
      vkw::MakeImageViewCreateInfo2D(dfg_image_.Handle(), kHdrFormat, VK_IMAGE_ASPECT_COLOR_BIT));

  const auto make_cube_sampler = [&allocator](std::uint32_t mips) {
    const VkSamplerCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .minLod = 0.0F,
        .maxLod = static_cast<float>(mips - 1),
    };
    return allocator.CreateSampler(info);
  };
  prefiltered_sampler_ = make_cube_sampler(kPrefilterMips);
  irradiance_sampler_ = make_cube_sampler(1);
  const VkSamplerCreateInfo dfg_sampler_info{
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_LINEAR,
      .minFilter = VK_FILTER_LINEAR,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .minLod = 0.0F,
      .maxLod = 0.0F,
  };
  dfg_sampler_ = allocator.CreateSampler(dfg_sampler_info);
  if (!prefiltered_view_ || !irradiance_view_ || !dfg_view_ || !prefiltered_sampler_
      || !irradiance_sampler_ || !dfg_sampler_) {
    vkr::log::Error("failed to create environment IBL views/samplers");
    ResetGpu();
    return false;
  }

  // 3. Build bake pipelines and descriptor set.
  vkw::Buffer sh_buffer =
      allocator.CreateBuffer(HostBufferDesc(sizeof(data.sh), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT));
  if (!sh_buffer || !sh_buffer.Write(std::span<const glm::vec4>(data.sh))) {
    vkr::log::Error("failed to create environment SH buffer");
    ResetGpu();
    return false;
  }
  const std::array<VkDescriptorSetLayoutBinding, 2> bindings = {{
      VkDescriptorSetLayoutBinding{
          .binding = 0,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
      VkDescriptorSetLayoutBinding{
          .binding = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
  }};
  vkw::DescriptorSetLayout layout;
  const auto fail = [this]() -> bool {
    ResetGpu();
    return false;
  };
  if (layout.Init(device, bindings) != VK_SUCCESS) {
    return fail();
  }
  const std::array<VkDescriptorPoolSize, 2> pool_sizes = {{
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
  }};
  vkw::DescriptorPool pool;
  if (pool.Init(device, pool_sizes, 1) != VK_SUCCESS) {
    return fail();
  }
  vkw::DescriptorSet set = pool.Allocate(layout);
  if (!set) {
    return fail();
  }
  const VkDescriptorImageInfo source_info{.sampler = equirect_sampler.Handle(),
                                          .imageView = equirect_view.Handle(),
                                          .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkDescriptorBufferInfo sh_info{sh_buffer.Handle(), 0, sizeof(data.sh)};
  const std::array<VkWriteDescriptorSet, 2> writes = {{
      VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           .dstSet = set.Handle(),
                           .dstBinding = 0,
                           .descriptorCount = 1,
                           .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                           .pImageInfo = &source_info},
      VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                           .dstSet = set.Handle(),
                           .dstBinding = 1,
                           .descriptorCount = 1,
                           .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                           .pBufferInfo = &sh_info},
  }};
  set.Update(writes);

  vkw::PipelineLayout pipeline_layout;
  const VkDescriptorSetLayout bake_set_layout = layout.Handle();
  if (pipeline_layout.Init(device, std::span(&bake_set_layout, 1), VK_SHADER_STAGE_FRAGMENT_BIT,
                           static_cast<std::uint32_t>(sizeof(BakePush)))
      != VK_SUCCESS) {
    return fail();
  }
  const std::array<VkFormat, 1> color_formats = {kHdrFormat};
  vkw::GraphicsPipeline prefilter_pipeline;
  vkw::GraphicsPipeline irradiance_pipeline;
  vkw::GraphicsPipeline dfg_pipeline;
  const auto build = [&](std::span<const std::uint32_t> frag, vkw::GraphicsPipeline &out) -> bool {
    return vkw::GraphicsPipelineBuilder(pipeline_layout.Handle(), std::span(fullscreen_vert_spv),
                                        frag)
               .ColorFormats(color_formats)
               .CullMode(VK_CULL_MODE_NONE)
               .Build(device, out)
           == VK_SUCCESS;
  };
  if (!build(bake_prefilter_frag_spv, prefilter_pipeline)
      || !build(bake_irradiance_frag_spv, irradiance_pipeline)
      || !build(bake_dfg_frag_spv, dfg_pipeline)) {
    vkr::log::Error("failed to create environment bake pipelines");
    return fail();
  }

  // 4. Precreate face/mip attachment views (kept alive until the bake batch
  //    has completed).
  std::vector<vkw::ImageView> prefilter_views;
  prefilter_views.reserve(6 * kPrefilterMips);
  for (std::uint32_t mip = 0; mip < kPrefilterMips; ++mip) {
    for (std::uint32_t face = 0; face < 6; ++face) {
      prefilter_views.push_back(MakeFaceView(allocator, prefiltered_image_, kHdrFormat, mip, face));
      if (!prefilter_views.back()) {
        vkr::log::Error("failed to create environment bake views");
        return fail();
      }
    }
  }
  std::array<vkw::ImageView, 6> irradiance_views;
  for (std::uint32_t face = 0; face < 6; ++face) {
    irradiance_views[face] = MakeFaceView(allocator, irradiance_image_, kHdrFormat, 0, face);
    if (!irradiance_views[face]) {
      return fail();
    }
  }

  // 5. Record all bake passes into one uploader batch.
  const auto record_fullscreen = [&](VkCommandBuffer cmd, vkw::GraphicsPipeline &pipeline,
                                     VkImageView view, VkExtent2D extent, glm::vec4 params) {
    const std::array<VkRenderingAttachmentInfo, 1> attachments = {
        vkw::MakeColorAttachment(view, vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F),
                                 VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
                                 VK_IMAGE_LAYOUT_GENERAL),
    };
    vkw::CmdBeginRendering(device, cmd, extent, attachments);
    vkw::CmdSetViewportScissor(device, cmd, extent);
    vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Handle());
    vkw::CmdPushConstants(device, cmd, pipeline_layout.Handle(), VK_SHADER_STAGE_FRAGMENT_BIT,
                          BakePush{.params = params});
    vkw::CmdDraw(device, cmd, 3, 1, 0, 0);
    vkw::CmdEndRendering(device, cmd);
  };
  if (uploader.Record([&](VkCommandBuffer cmd) {
        for (const vkw::Image *image : {&prefiltered_image_, &irradiance_image_, &dfg_image_}) {
          vkw::CmdImageBarrier(
              device, cmd, image->Handle(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
              VK_IMAGE_LAYOUT_GENERAL, vkw::stage::kTopOfPipe, vkw::access::kNone,
              vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite, 0,
              VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS);
        }
        vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  pipeline_layout.Handle(), 0, set);
        for (std::uint32_t mip = 0; mip < kPrefilterMips; ++mip) {
          const std::uint32_t size = std::max(kPrefilterSize >> mip, 1U);
          const float roughness = static_cast<float>(mip) / static_cast<float>(kPrefilterMips - 1);
          for (std::uint32_t face = 0; face < 6; ++face) {
            record_fullscreen(cmd, prefilter_pipeline, prefilter_views[mip * 6 + face].Handle(),
                              {size, size},
                              glm::vec4(static_cast<float>(face), roughness, 0.0F, 0.0F));
          }
        }
        for (std::uint32_t face = 0; face < 6; ++face) {
          record_fullscreen(cmd, irradiance_pipeline, irradiance_views[face].Handle(),
                            {kIrradianceSize, kIrradianceSize},
                            glm::vec4(static_cast<float>(face), 0.0F, 0.0F, 0.0F));
        }
        record_fullscreen(cmd, dfg_pipeline, dfg_view_.Handle(), {kDfgSize, kDfgSize},
                          glm::vec4(0.0F));
        for (const vkw::Image *image : {&prefiltered_image_, &irradiance_image_, &dfg_image_}) {
          vkw::CmdImageBarrier(device, cmd, image->Handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                               VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                               vkw::stage::kColorAttachmentOutput,
                               vkw::access::kColorAttachmentWrite, vkw::stage::kFragmentShader,
                               vkw::access::kShaderSampledRead, 0, VK_REMAINING_MIP_LEVELS, 0,
                               VK_REMAINING_ARRAY_LAYERS);
        }
      })
      != VK_SUCCESS) {
    vkr::log::Error("failed to record environment bake");
    return fail();
  }
  std::uint64_t bake_value = 0;
  if (uploader.Flush(bake_value) != VK_SUCCESS || uploader.Wait(bake_value) != VK_SUCCESS) {
    vkr::log::Error("failed to run environment bake");
    return fail();
  }
  prefilter_views.clear();
  for (vkw::ImageView &view : irradiance_views) {
    view.Reset();
  }

  // 6. Register the baked maps in the bindless registry.
  prefiltered_handle_ = bindless.RegisterSampledCube(prefiltered_view_.Handle());
  irradiance_handle_ = bindless.RegisterSampledCube(irradiance_view_.Handle());
  dfg_handle_ = bindless.RegisterSampled(dfg_view_.Handle());
  prefiltered_sampler_handle_ = bindless.RegisterSampler(prefiltered_sampler_.Handle());
  irradiance_sampler_handle_ = bindless.RegisterSampler(irradiance_sampler_.Handle());
  dfg_sampler_handle_ = bindless.RegisterSampler(dfg_sampler_.Handle());
  if (!prefiltered_handle_ || !irradiance_handle_ || !dfg_handle_ || !prefiltered_sampler_handle_
      || !irradiance_sampler_handle_ || !dfg_sampler_handle_) {
    vkr::log::Error("bindless registry full while registering environment maps");
    Shutdown(bindless);
    return false;
  }
  registered_ = true;
  indices_ = EnvironmentIndices{
      .prefiltered_cube = prefiltered_handle_.index,
      .prefiltered_sampler = prefiltered_sampler_handle_.index,
      .irradiance_cube = irradiance_handle_.index,
      .irradiance_sampler = irradiance_sampler_handle_.index,
      .dfg_lut = dfg_handle_.index,
      .dfg_sampler = dfg_sampler_handle_.index,
      .prefilter_max_mip = static_cast<float>(kPrefilterMips - 1),
  };
  equirect_image.Reset();
  equirect_view.Reset();
  equirect_sampler.Reset();
  return true;
}

void EnvironmentBaker::Shutdown(BindlessResources &bindless) {
  if (registered_) {
    static_cast<void>(bindless.UnregisterSampledCube(prefiltered_handle_));
    static_cast<void>(bindless.UnregisterSampledCube(irradiance_handle_));
    static_cast<void>(bindless.UnregisterSampled(dfg_handle_));
    static_cast<void>(bindless.UnregisterSampler(prefiltered_sampler_handle_));
    static_cast<void>(bindless.UnregisterSampler(irradiance_sampler_handle_));
    static_cast<void>(bindless.UnregisterSampler(dfg_sampler_handle_));
    registered_ = false;
  }
  prefiltered_handle_ = {};
  irradiance_handle_ = {};
  dfg_handle_ = {};
  prefiltered_sampler_handle_ = {};
  irradiance_sampler_handle_ = {};
  dfg_sampler_handle_ = {};
  ResetGpu();
}

}  // namespace vkr
