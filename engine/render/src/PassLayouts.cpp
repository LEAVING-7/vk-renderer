#include "render/PassLayouts.hpp"

#include <array>

#include "render/ShaderLayout.hpp"

namespace vkr {

auto PassLayouts::Init(const vkw::Device &device, const vkw::DescriptorSetLayout &bindless_layout)
    -> bool {
  Shutdown();
  const VkShaderStageFlags ubo_stages =
      VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
  vkw::DescriptorSetLayoutBuilder frame_builder;
  frame_builder.AddBinding(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, ubo_stages)
      .AddBinding(1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, ubo_stages)
      .AddBinding(2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, ubo_stages);
  if (frame_builder.Build(device, frame_layout_) != VK_SUCCESS) {
    return false;
  }
  const VkShaderStageFlags sampled_stages =
      VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
  vkw::DescriptorSetLayoutBuilder pass_builder;
  for (std::uint32_t binding = 0; binding <= 4; ++binding) {
    pass_builder.AddBinding(binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, sampled_stages);
  }
  pass_builder.AddBinding(5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampled_stages)
      .AddBinding(6, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, sampled_stages)
      .AddBinding(7, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, sampled_stages)
      .AddBinding(8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                  sampled_stages)  // Hi-Z for culling
      .AddBinding(9, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                  sampled_stages)  // bloom / post sampling
      .AddBinding(10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                  sampled_stages)  // TAA history
      .AddBinding(11, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                  sampled_stages);  // shadow map debug view
  if (pass_builder.Build(device, pass_layout_,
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
