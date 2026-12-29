#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"

#include <volk.h>

namespace vkr {

// Size-dependent deferred targets: depth, compact GBuffer RT0..RT3, HDR and
// the max-depth Hi-Z pyramid (R32_SFLOAT mip chain). All images are kept in
// VK_IMAGE_LAYOUT_GENERAL.
class RenderTargets final {
 public:
  static constexpr std::uint32_t kBloomMipCount = 5;
  static constexpr std::uint32_t kTaaHistoryCount = 2;
  static constexpr std::array<VkFormat, 4> kPreferredFormats = {
      VK_FORMAT_R8G8B8A8_SRGB,
      VK_FORMAT_A2B10G10R10_UNORM_PACK32,
      VK_FORMAT_R8G8B8A8_UNORM,
      VK_FORMAT_B10G11R11_UFLOAT_PACK32,
  };
  static constexpr std::array<VkFormat, 4> kFallbackFormats = {
      VK_FORMAT_R8G8B8A8_SRGB,
      VK_FORMAT_R16G16B16A16_SFLOAT,
      VK_FORMAT_R8G8B8A8_UNORM,
      VK_FORMAT_R16G16B16A16_SFLOAT,
  };

  RenderTargets() = default;
  RenderTargets(const RenderTargets &) = delete;
  auto operator=(const RenderTargets &) -> RenderTargets & = delete;
  ~RenderTargets() = default;

  // Queries attachment+sampled support for the compact GBuffer formats and
  // falls back to 16F targets where required.
  static auto SelectFormats(const vkw::Device &device) -> std::array<VkFormat, 4>;

  auto Create(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
              VkExtent2D extent, const std::array<VkFormat, 4> &formats) -> bool;
  void Destroy();

  [[nodiscard]]
  auto Extent() const -> VkExtent2D {
    return extent_;
  }

  [[nodiscard]]
  auto Formats() const -> const std::array<VkFormat, 4> & {
    return formats_;
  }

  [[nodiscard]]
  auto DepthImage() const -> VkImage {
    return depth_image_.Handle();
  }

  [[nodiscard]]
  auto DepthView() const -> VkImageView {
    return depth_view_.Handle();
  }

  [[nodiscard]]
  auto GBufferImage(std::size_t index) const -> VkImage {
    return gbuffer_images_[index].Handle();
  }

  [[nodiscard]]
  auto GBufferView(std::size_t index) const -> VkImageView {
    return gbuffer_views_[index].Handle();
  }

  [[nodiscard]]
  auto HdrImage() const -> VkImage {
    return hdr_image_.Handle();
  }

  [[nodiscard]]
  auto HdrView() const -> VkImageView {
    return hdr_view_.Handle();
  }

  [[nodiscard]]
  auto AoImage() const -> VkImage {
    return ao_image_.Handle();
  }

  [[nodiscard]]
  auto AoView() const -> VkImageView {
    return ao_view_.Handle();
  }

  [[nodiscard]]
  auto BloomImage(std::uint32_t mip) const -> VkImage {
    return mip < kBloomMipCount ? bloom_images_[mip].Handle() : VK_NULL_HANDLE;
  }

  [[nodiscard]]
  auto BloomView(std::uint32_t mip) const -> VkImageView {
    return mip < kBloomMipCount ? bloom_views_[mip].Handle() : VK_NULL_HANDLE;
  }

  [[nodiscard]]
  auto BloomExtent(std::uint32_t mip) const -> VkExtent2D {
    return mip < kBloomMipCount ? bloom_extents_[mip] : VkExtent2D{};
  }

  [[nodiscard]]
  auto TaaImage(std::uint32_t index) const -> VkImage {
    return index < kTaaHistoryCount ? taa_images_[index].Handle() : VK_NULL_HANDLE;
  }

  [[nodiscard]]
  auto TaaView(std::uint32_t index) const -> VkImageView {
    return index < kTaaHistoryCount ? taa_views_[index].Handle() : VK_NULL_HANDLE;
  }

  [[nodiscard]]
  auto HiZAvailable() const -> bool {
    return hiz_available_;
  }

  [[nodiscard]]
  auto HiZImage() const -> VkImage {
    return hiz_image_.Handle();
  }

  [[nodiscard]]
  auto HiZView() const -> VkImageView {
    return hiz_view_.Handle();
  }

  [[nodiscard]]
  auto HiZMipView(std::uint32_t mip) const -> VkImageView {
    return mip < hiz_mip_views_.size() ? hiz_mip_views_[mip].Handle() : VK_NULL_HANDLE;
  }

  [[nodiscard]]
  auto HiZMipCount() const -> std::uint32_t {
    return hiz_mip_count_;
  }

 private:
  void ResetResources();
  void ResetHiZ();

  VkExtent2D extent_{};
  std::array<VkFormat, 4> formats_{};
  vkw::Image depth_image_;
  vkw::ImageView depth_view_;
  std::array<vkw::Image, 4> gbuffer_images_;
  std::array<vkw::ImageView, 4> gbuffer_views_;
  vkw::Image hdr_image_;
  vkw::ImageView hdr_view_;
  vkw::Image ao_image_;
  vkw::ImageView ao_view_;
  std::array<vkw::Image, kBloomMipCount> bloom_images_;
  std::array<vkw::ImageView, kBloomMipCount> bloom_views_;
  std::array<VkExtent2D, kBloomMipCount> bloom_extents_{};
  std::array<vkw::Image, kTaaHistoryCount> taa_images_;
  std::array<vkw::ImageView, kTaaHistoryCount> taa_views_;
  vkw::Image hiz_image_;
  vkw::ImageView hiz_view_;
  std::vector<vkw::ImageView> hiz_mip_views_;
  std::uint32_t hiz_mip_count_ = 0;
  bool hiz_available_ = false;
  bool created_ = false;
};

}  // namespace vkr
