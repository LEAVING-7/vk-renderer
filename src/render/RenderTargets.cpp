#include "render/RenderTargets.hpp"

#include "core/GpuCommon.hpp"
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

void RenderTargets::ResetResources() {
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
  created_ = false;
}

void RenderTargets::Destroy() { ResetResources(); }

auto RenderTargets::Create(const vkw::Device &device, vkw::Allocator &allocator,
                           vkw::Uploader &uploader, VkExtent2D extent,
                           const std::array<VkFormat, 4> &formats) -> bool {
  ResetResources();
  extent_ = extent;
  formats_ = formats;

  auto create_image = [&allocator, extent](VkFormat format, VkImageUsageFlags usage,
                                           VkImageAspectFlags aspect, const char *name,
                                           vkw::Image &image, vkw::ImageView &view) -> bool {
    image = allocator.CreateImage(vkw::MakeImageCreateInfo2D(format, extent, usage));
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

  if (!create_image(kDepthFormat,
                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_DEPTH_BIT, "depth", depth_image_, depth_view_)) {
    ResetResources();
    return false;
  }
  for (std::size_t i = 0; i < formats_.size(); ++i) {
    if (!create_image(formats_[i], VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, "GBuffer", gbuffer_images_[i],
                      gbuffer_views_[i])) {
      ResetResources();
      return false;
    }
  }
  if (!create_image(kHdrFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, "HDR", hdr_image_, hdr_view_)) {
    ResetResources();
    return false;
  }
  if (!create_image(VK_FORMAT_R8_UNORM,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, "AO", ao_image_, ao_view_)) {
    ResetResources();
    return false;
  }

  std::uint64_t value = 0;
  if (uploader.Record([&device, this](VkCommandBuffer cmd) {
        vkw::CmdInitImageGeneral(device, cmd, depth_image_.Handle(), VK_IMAGE_ASPECT_DEPTH_BIT);
        for (const vkw::Image &image : gbuffer_images_) {
          vkw::CmdInitImageGeneral(device, cmd, image.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        }
        vkw::CmdInitImageGeneral(device, cmd, hdr_image_.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
        vkw::CmdInitImageGeneral(device, cmd, ao_image_.Handle(), VK_IMAGE_ASPECT_COLOR_BIT);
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
