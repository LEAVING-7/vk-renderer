#include "editor/DebugUi.hpp"

#include <array>
#include <cmath>
#include <cstring>

#include "core/Log.hpp"
#include "vkw/Common.hpp"
#include "vkw/DebugUtils.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <volk.h>

namespace vkr {
namespace {

void CheckImGuiResult(VkResult result) {
  if (result != VK_SUCCESS) {
    vkr::log::Error("ImGui Vulkan backend failed ({})", vkw::VkResultName(result));
  }
}

}  // namespace

auto DebugUi::Init(SDL_Window *window, const vkw::Device &device, VkFormat color_format,
                   std::uint32_t image_count) -> bool {
  const std::array<VkDescriptorPoolSize, 2> pool_sizes = {
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                           IMGUI_IMPL_VULKAN_MINIMUM_SAMPLED_IMAGE_POOL_SIZE},
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLER, IMGUI_IMPL_VULKAN_MINIMUM_SAMPLER_POOL_SIZE},
  };
  const VkDescriptorPoolCreateInfo pool_info{
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
      .maxSets = IMGUI_IMPL_VULKAN_MINIMUM_SAMPLED_IMAGE_POOL_SIZE
                 + IMGUI_IMPL_VULKAN_MINIMUM_SAMPLER_POOL_SIZE,
      .poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size()),
      .pPoolSizes = pool_sizes.data(),
  };
  if (device->vkCreateDescriptorPool(device.Handle(), &pool_info, nullptr, &imgui_pool_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create ImGui descriptor pool");
    return false;
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  ImGui::StyleColorsDark();
  ImGui::GetStyle().FrameRounding = 3.0F;
  // Sync UI size with the display's content scale (Windows DPI scaling,
  // Android density): without this the UI is sized in physical pixels and
  // looks tiny on scaled displays. Re-polled every frame via PollDisplayScale.
  ui_scale_ = 1.0F;
  ApplyDisplayScale(SDL_GetWindowDisplayScale(window));

  if (!ImGui_ImplSDL3_InitForVulkan(window)) {
    vkr::log::Error("ImGui_ImplSDL3_InitForVulkan failed");
    return false;
  }
  imgui_color_format_ = color_format;
  ImGui_ImplVulkan_InitInfo init_info{};
  init_info.ApiVersion = device.ApiVersion() != 0 ? device.ApiVersion() : VK_API_VERSION_1_3;
  init_info.Instance = device.Inst().Handle();
  init_info.PhysicalDevice = device.PhysicalDevice();
  init_info.Device = device.Handle();
  init_info.QueueFamily = device.GraphicsQueue().family_index;
  init_info.Queue = device.GraphicsQueue().queue;
  init_info.DescriptorPool = imgui_pool_;
  init_info.MinImageCount = 2;
  init_info.ImageCount = image_count;
  init_info.UseDynamicRendering = true;
  init_info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
  init_info.PipelineInfoMain.PipelineRenderingCreateInfo = VkPipelineRenderingCreateInfoKHR{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR,
      .viewMask = 0,
      .colorAttachmentCount = 1,
      .pColorAttachmentFormats = &imgui_color_format_,
  };
  init_info.CheckVkResultFn = &CheckImGuiResult;
  // The backend calls through volk's global function pointers; vkwrap only
  // fills its own dispatch tables, so load the globals for this
  // instance/device here.
  volkLoadInstance(device.Inst().Handle());
  volkLoadDevice(device.Handle());
  if (!ImGui_ImplVulkan_Init(&init_info)) {
    vkr::log::Error("ImGui_ImplVulkan_Init failed");
    return false;
  }
  initialized_ = true;
  return true;
}

void DebugUi::Shutdown(const vkw::Device &device) {
  if (initialized_) {
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    initialized_ = false;
  }
  if (imgui_pool_ != VK_NULL_HANDLE && device) {
    device->vkDestroyDescriptorPool(device.Handle(), imgui_pool_, nullptr);
    imgui_pool_ = VK_NULL_HANDLE;
  }
}

void DebugUi::ProcessEvent(const SDL_Event &event) {
  if (initialized_) {
    ImGui_ImplSDL3_ProcessEvent(&event);
  }
}

auto DebugUi::WantCaptureMouse() const -> bool {
  return initialized_ && ImGui::GetIO().WantCaptureMouse;
}

auto DebugUi::WantCaptureKeyboard() const -> bool {
  return initialized_ && ImGui::GetIO().WantCaptureKeyboard;
}

void DebugUi::PollDisplayScale(SDL_Window *window) {
  ApplyDisplayScale(SDL_GetWindowDisplayScale(window));
}

void DebugUi::ApplyDisplayScale(float new_scale) {
  if (!(new_scale > 0.0F)) {
    new_scale = 1.0F;
  }
  if (std::fabs(new_scale - ui_scale_) < 0.01F) {
    return;
  }
  // ScaleAllSizes is multiplicative, so rescale by the ratio; FontScaleDpi
  // is absolute and also drives the (dynamic) font atlas rasterization.
  ImGui::GetStyle().ScaleAllSizes(new_scale / ui_scale_);
  ImGui::GetStyle().FontScaleDpi = new_scale;
  ui_scale_ = new_scale;
}

void DebugUi::BeginFrame() {
  ImGui_ImplVulkan_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
}

void DebugUi::EndFrame() { ImGui::Render(); }

auto DebugUi::DrawData() -> ImDrawData * { return ImGui::GetDrawData(); }

void DebugUi::SelectEntity(const UiContext &context, entt::entity entity) {
  selected_entity_ = entity;
  const char *name = "";
  if (context.world != nullptr && context.world->Registry().valid(entity)) {
    if (const Name *component = context.world->Registry().try_get<Name>(entity);
        component != nullptr) {
      name = component->value.c_str();
    }
  }
  std::strncpy(inspector_name_, name, sizeof(inspector_name_) - 1);
  inspector_name_[sizeof(inspector_name_) - 1] = '\0';
}

void DebugUi::Build(const UiContext &context) {
  BuildSceneWindow(context);
  BuildInspectorWindow(context);
  BuildAnimationWindow(context);
  BuildDebugWindow(context);
  if (show_perf_) {
    BuildPerfWindow(context);
  }
  if (show_demo_) {
    ImGui::ShowDemoWindow(&show_demo_);
  }
}

}  // namespace vkr
