/*
 * The Vulkan driver on its own, entered the way a Vulkan loader enters it.
 *
 * SPDX-License-Identifier: MIT
 */

#include <vulkan/vulkan_core.h>

/* Declared by hand rather than through vk_icd.h, which declares the types but not these three
 * functions: an ICD's entry points are found by dlsym in a normal build and there is nothing to
 * dlsym here. Prototypes copied from Mesa's own vk_icd definitions. */
VkResult vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t *pSupportedVersion);
PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance instance, const char *pName);
PFN_vkVoidFunction vk_icdGetPhysicalDeviceProcAddr(VkInstance instance, const char *pName);

int main(int argc, char *argv[])
{
    uint32_t version = 5;

    (void)argc;
    (void)argv;

    if (vk_icdNegotiateLoaderICDInterfaceVersion(&version) != VK_SUCCESS)
        return 1;
    if (vk_icdGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance") == NULL)
        return 2;
    if (vk_icdGetPhysicalDeviceProcAddr(VK_NULL_HANDLE, "vkGetPhysicalDeviceProperties2") == NULL)
        return 3;
    return 0;
}
