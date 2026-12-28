// VulkanMemoryAllocator 구현부 (한 파일에서 한 번만)
#include "../third_party/volk/volk.h"
#pragma warning(push, 0)
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#include "../third_party/vma/vk_mem_alloc.h"
