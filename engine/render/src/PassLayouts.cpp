#include "render/PassLayouts.hpp"

#include <array>

#include "render/ShaderLayout.hpp"

namespace vkr {

auto PassLayouts::Init(const vkw::Device &device, const vkw::DescriptorSetLayout &bindless_layout)
    -> bool {
  Shutdown();
  const auto ubo = [](std::uint32_t binding) {
    return VkDescriptorSetLayoutBinding{
        .binding = binding,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = 1,
        .stageFlags =
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT,
    };
  };
  const std::array<VkDescriptorSetLayoutBinding, 3> frame_bindings = {ubo(0), ubo(1), ubo(2)};
  if (frame_layout_.Init(device, frame_bindings) != VK_SUCCESS) {
    return false;
  }
  const auto sampled = [](std::uint32_t binding, VkDescriptorType type) {
    return VkDescriptorSetLayoutBinding{
        .binding = binding,
        .descriptorType = type,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT,
    };
  };
  const std::array<VkDescriptorSetLayoutBinding, 12> pass_bindings = {
      sampled(0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),
      sampled(1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),
      sampled(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),
      sampled(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),
      sampled(4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),
      sampled(5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),
      sampled(6, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),
      sampled(7, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),
      sampled(8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),   // Hi-Z for culling
      sampled(9, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),   // bloom / post sampling
      sampled(10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),  // TAA history
      sampled(11, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE),           // shadow map debug view
  };
  if (pass_layout_.Init(device, pass_bindings,
                        VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR)
      != VK_SUCCESS) {
    return false;
  }
  const std::array<VkDescriptorSetLayout, 3> set_layouts = {
      frame_layout_.Handle(), pass_layout_.Handle(), bindless_layout.Handle()};
  return layout_.Init(device, set_layouts, VK_SHADER_STAGE_VERTEX_BIT,
                      static_cast<std::uint32_t>(sizeof(PushConstants)))
         == VK_SUCCESS;
}

void PassLayouts::Shutdown() {
  layout_.Reset();
  pass_layout_.Reset();
  frame_layout_.Reset();
}

}  // namespace vkr
