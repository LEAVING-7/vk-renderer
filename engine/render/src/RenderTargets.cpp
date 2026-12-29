#include "render/RenderTargets.hpp"

#include <algorithm>

#include "gpu/GpuCommon.hpp"
#include "core/Log.hpp"
#include "vkw/Commands.hpp"

namespace vkr {
namespace {

auto SupportsAttachmentAndSampling(const vkw::Device &device, VkFormat format) -> bool {
  VkFormatProperties props{};
  device.Inst()->vkGetPhysicalDeviceFormatProperties(device.PhysicalDevice(), format, &props);
  const VkFormatFeatureFlags required =
      VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
  return (props.optimalTilingFeatures & required) == required;
}

}  // namespace

auto RenderTargets::SelectFormats(const vkw::Device &device) -> std::array<VkFormat, 4> {
  std::array<VkFormat, 4> formats = kPreferredFormats;
  for (std::size_t i = 0; i < formats.size(); ++i) {
    if (!SupportsAttachmentAndSampling(device, formats[i])) {
      vkr::log::Warning("GBuffer format {} unsupported for attachment+sampling; using fallback",
                        static_cast<int>(formats[i]));
      formats[i] = kFallbackFormats[i];
    }
  }
  return formats;
}

void RenderTargets::ResetHiZ() {
  hiz_mip_views_.clear();
  hiz_view_.Reset();
  hiz_image_.Reset();
  hiz_mip_count_ = 0;
  hiz_available_ = false;
}

void RenderTargets::ResetResources() {
  ResetHiZ();
  depth_view_.Reset();
  depth_image_.Reset();
  for (std::size_t i = 0; i < gbuffer_views_.size(); ++i) {
    gbuffer_views_[i].Reset();
    gbuffer_images_[i].Reset();
  }
  hdr_view_.Reset();
  hdr_image_.Reset();
  ao_view_.Reset();
  ao_image_.Reset();
  for (std::uint32_t i = 0; i < kBloomMipCount; ++i) {
    bloom_views_[i].Reset();
    bloom_images_[i].Reset();
    bloom_extents_[i] = {};
  }
  for (std::uint32_t i = 0; i < kTaaHistoryCount; ++i) {
    taa_views_[i].Reset();
    taa_images_[i].Reset();
  }
  created_ = false;
}

void RenderTargets::Destroy() { ResetResources(); }

auto RenderTargets::Create(const vkw::Device &device, vkw::Allocator &allocator,
                           vkw::Uploader &uploader, VkExtent2D extent,
                           const std::array<VkFormat, 4> &formats) -> bool {
  ResetResources();
  extent_ = extent;
  formats_ = formats;

  auto create_image = [&allocator](VkExtent2D image_extent, VkFormat format,
                                   VkImageUsageFlags usage, VkImageAspectFlags aspect,
                                   const char *name, vkw::Image &image,
                                   vkw::ImageView &view) -> bool {
    image = allocator.CreateImage(
        vkw::MakeImageCreateInfo2D(format, image_extent, usage));
    if (!image) {
      vkr::log::Error("failed to create {} image", name);
      return false;
    }
    view =
        allocator.CreateImageView(vkw::MakeImageViewCreateInfo2D(image.Handle(), format, aspect));
    if (!view) {
      vkr::log::Error("failed to create {} image view", name);
      return false;
    }
    return true;
  };

  if (!create_image(extent, kDepthFormat,
                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_DEPTH_BIT, "depth", depth_image_, depth_view_)) {
    ResetResources();
    return false;
  }
  for (std::size_t i = 0; i < formats_.size(); ++i) {
    if (!create_image(extent, formats_[i],
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, "GBuffer", gbuffer_images_[i],
                      gbuffer_views_[i])) {
      ResetResources();
      return false;
    }
  }
  if (!create_image(extent, kHdrFormat,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, "HDR", hdr_image_, hdr_view_)) {
    ResetResources();
    return false;
  }
  if (!create_image(extent, VK_FORMAT_R8_UNORM,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, "AO", ao_image_, ao_view_)) {
    ResetResources();
    return false;
  }
  for (std::uint32_t mip = 0; mip < kBloomMipCount; ++mip) {
    const VkExtent2D bloom_extent{std::max(1U, extent.width >> (mip + 1U)),
                                  std::max(1U, extent.height >> (mip + 1U))};
    bloom_extents_[mip] = bloom_extent;
    if (!create_image(bloom_extent, kHdrFormat,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, "bloom", bloom_images_[mip],
                      bloom_views_[mip])) {
      ResetResources();
      return false;
    }
  }
  for (std::uint32_t i = 0; i < kTaaHistoryCount; ++i) {
    if (!create_image(extent, kHdrFormat,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, "TAA history", taa_images_[i],
                      taa_views_[i])) {
      ResetResources();
      return false;
    }
  }

  VkFormatProperties hiz_properties{};
  device.Inst()->vkGetPhysicalDeviceFormatProperties(device.PhysicalDevice(), VK_FORMAT_R32_SFLOAT,
                                                     &hiz_properties);
  const VkFormatFeatureFlags hiz_features =
      VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
  if ((hiz_properties.optimalTilingFeatures & hiz_features) == hiz_features) {
    const std::uint32_t mips = vkw::MipLevelCount(extent.width, extent.height);
    hiz_image_ = allocator.CreateImage(
        vkw::MakeImageCreateInfo2D(VK_FORMAT_R32_SFLOAT, extent,
                                   VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, mips));
    if (hiz_image_) {
      hiz_view_ = allocator.CreateImageView(vkw::MakeImageViewCreateInfo2D(
          hiz_image_.Handle(), VK_FORMAT_R32_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, mips));
    }
    if (hiz_view_) {
      hiz_mip_views_.resize(mips);
      for (std::uint32_t mip = 0; mip < mips; ++mip) {
        hiz_mip_views_[mip] = allocator.CreateImageView(vkw::MakeImageViewCreateInfo2D(
            hiz_image_.Handle(), VK_FORMAT_R32_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, 1, mip));
        if (!hiz_mip_views_[mip]) {
          break;
        }
      }
    }
    if (hiz_image_ && hiz_view_ && hiz_mip_views_.size() == mips
        && std::all_of(hiz_mip_views_.begin(), hiz_mip_views_.end(),
                       [](const vkw::ImageView &view) { return static_cast<bool>(view); })) {
      hiz_mip_count_ = mips;
      hiz_available_ = true;
    } else {
      vkr::log::Warning("failed to create Hi-Z pyramid; occlusion culling disabled");
      ResetHiZ();
    }
  } else {
    vkr::log::Warning("R32_SFLOAT storage/sampling unsupported; occlusion culling disabled");
  }

  std::uint64_t value = 0;
  if (uploader.Record([&device, this](VkCommandBuffer cmd) {
        vkw::CmdInitImageGeneral(device, cmd, depth_image_.Handle(), VK_IMAGE_ASPECT_DEPTH_BIT);
        for (const vkw::Image &image : gbuffer_images_) {
          vkw::CmdInitImageGeneral(device, cmd, image.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        }
        vkw::CmdInitImageGeneral(device, cmd, hdr_image_.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        vkw::CmdInitImageGeneral(device, cmd, ao_image_.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        for (const vkw::Image &image : bloom_images_) {
          vkw::CmdInitImageGeneral(device, cmd, image.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        }
        for (const vkw::Image &image : taa_images_) {
          vkw::CmdInitImageGeneral(device, cmd, image.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        }
        if (hiz_available_) {
          vkw::CmdInitImageGeneral(device, cmd, hiz_image_.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        }
      }) != VK_SUCCESS
      || uploader.Flush(value) != VK_SUCCESS || uploader.Wait(value) != VK_SUCCESS) {
    vkr::log::Error("failed to transition deferred targets to GENERAL");
    ResetResources();
    return false;
  }
  created_ = true;
  return true;
}

}  // namespace vkr
