// Single translation unit that compiles the Vulkan Memory Allocator implementation.
// vk_mem_alloc.h is only included here with VMA_IMPLEMENTATION defined; every other
// translation unit includes <vk_mem_alloc.h> without it.

#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
