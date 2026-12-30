# Mesa on the PlayStation 4

RADV, zink, EGL and OpenGL ES for the PlayStation 4, selected with `-Dplatforms=console`.

| what | where |
|---|---|
| the winsys: memory, the ring, submission | `src/amd/vulkan/winsys/console` |
| the swapchain | `src/vulkan/wsi/wsi_console*` |
| the EGL platform | `src/egl/drivers/dri2/platform_console.c` |
| what the GPU does differently | the fields that `ac_gpu_info.c` sets for `CHIP_LIVERPOOL` |

Files ending in `_orbis` call the console's system libraries. Their `_host` twins do nothing, and let the whole driver
build and run on Linux without a console or a GPU.

## Building for the console

orbsdk builds and installs it: `tools/orbis-portlib.sh build orbis-mesa` there runs meson with
`-Ddefault_library=static`, which gives the archives a console program is linked with, and then `portlib/` here, which
installs them with their headers and package files.

`portlib/test/run-package-test.sh` builds a small project against the installed package.

## Checking on Linux

    build-support/orbis/host-build.sh               # build, run the probes, compare with reference/
    build-support/orbis/host-build.sh --gate-test   # show that the check can fail
    build-support/orbis/host-build.sh --record      # accept what the driver does now

It needs x86_64 Linux and nix. It fails when a probe exits with an error, takes too long or writes `FAILED`.

The programs run twice, on the PS4's GPU and on the PS5's. `RADV_CONSOLE_GPU=prospero` selects the PS5's in a program of
your own. Mesa has no PS5, so its GPU is described as the BC-250's `CHIP_GFX1013`. The CTS below ran on a PS5 with it.

`reference/` has the command streams and shaders of nine small programs, and `radeon_info`. A change to the driver that
moves them must say why. Buffer contents, descriptors among them, are not recorded.

On a machine with a GPU, `streamprobe --verify <case>` also checks what was drawn or written.

## Checking on the console

`tools/cts-cases.py` chooses the cases of the Vulkan CTS that `reference/cts-cases.txt` lists. `tools/ctsref.py`
compares a run with `reference/cts-ps4.txt` or `reference/cts-ps5.txt` by the names of the tests: equal totals have
hidden different failures.

On the PS5, `deqp-vk` must not flush its log after every XML element. The console throttles many small file writes, and
a run of 25 seconds then takes 20 minutes.
