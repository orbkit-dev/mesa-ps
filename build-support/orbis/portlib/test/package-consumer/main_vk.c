/*
 * The falsifier for the OrbisMesa portlib package, Vulkan side: RADV as a statically linked ICD, with
 * no gallium and no EGL.
 *
 * ⚠ THE ENTRY POINTS ARE THE ICD's, NOT vkCreateInstance, AND THAT IS NOT A SHORTCUT. There is no
 * Vulkan loader on this target - the kit's vkloader/ is what calls into the driver - so the three
 * symbols below are the whole interface libvulkan_radeon.a offers to the outside:
 * vk_icdNegotiateLoaderICDInterfaceVersion, vk_icdGetInstanceProcAddr and
 * vk_icdGetPhysicalDeviceProcAddr, which is exactly what llvm-nm reports as defined and exported in
 * that archive. A TU calling vkCreateInstance would be testing a loader nobody ships.
 *
 * ⚠ AND THIS IS WHERE --whole-archive EARNS ITS PLACE IN THE PACKAGE. Reaching
 * vk_icdGetInstanceProcAddr pulls in the trampoline, and Mesa's generated dispatch tables reference
 * their entry points WEAKLY: a weak undefined reference resolves to zero rather than fetching an
 * archive member. Measured on hardware and recorded in tools/gllinkprobe.sh - without
 * --whole-archive this file would link clean, every table slot NULL, and the first
 * vk_tramp_* call would be `jmpq *%rax` with rax = 0. So a link that succeeds here does not
 * prove much; a link that succeeds here AND whose executable has no undefined vk_common_* left does.
 * run-package-test.sh checks that second half with llvm-nm.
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
