# Mesa for PlayStation 4 and PlayStation 5

This is a fork of [Mesa](https://mesa3d.org), the open source graphics library, that runs on the PS4 and the PS5.
Programs for these consoles get **Vulkan** from RADV, Mesa's driver for AMD GPUs, and **OpenGL** from zink, which draws
through Vulkan.

It is based on **Mesa 26.3.3**. The fork is unofficial: neither the Mesa project nor Sony supports it.

## How it fits together

```mermaid
flowchart TD
    app["Your program"]
    app -->|OpenGL| zink["zink + EGL"]
    app -->|Vulkan| radv["RADV"]
    zink --> radv
    radv --> winsys["Console winsys<br/>memory, submission, fences"]
    radv --> wsi["Console swapchain<br/>images on the TV"]
    winsys --> ps4["PS4 system"]
    winsys --> ps5["PS5 system"]
    winsys --> host["Linux, no GPU<br/>for tests"]
    wsi --> ps4
    wsi --> ps5
    wsi --> host
    classDef added fill:#1f6feb,stroke:#1f6feb,color:#ffffff
    class winsys,wsi,host added
```

Blue is new in this fork. The rest is Mesa with small changes.

On Linux, RADV talks to the kernel driver `amdgpu`. A console has no such driver, so this fork has its own layer, the
*winsys*, that calls the console's system libraries directly. Both consoles share one winsys, and only a few files are
specific to each.

## What works

| | PS4 | PS5 |
|---|---|---|
| GPU | Liverpool, GFX7 | GFX10, described to Mesa as the BC-250 |
| Vulkan (RADV) | reports 1.3 | reports 1.4 |
| OpenGL (zink) | yes | yes |
| Images on the TV | yes | yes |
| Ray queries | no | yes |
| Tried with | OpenGothic, RetroArch | OpenGothic, an OpenGL 4.6 test program |

PS5 support is new and has run far fewer programs than PS4 support.

We also run 1268 selected cases of Khronos' Vulkan test suite on both consoles. This is a small part of the suite and
**not a claim of conformance**.

| | Pass | Fail | Not supported |
|---|---|---|---|
| PS4 | 979 | 1 | 287 |
| PS5 | 1046 | 29 | 193 |

One more PS4 case passes with a quality warning. The result of every case is in
[`build-support/orbis/reference`](../build-support/orbis/reference).

## What we added

| What | Why | Where |
|---|---|---|
| Console winsys | GPU memory, submission and fences without a Linux kernel driver | [`src/amd/vulkan/winsys/console`](../src/amd/vulkan/winsys/console) |
| Console swapchain | Shows Vulkan images on the TV | [`src/vulkan/wsi/wsi_console*`](../src/vulkan/wsi) |
| EGL platform | Lets OpenGL programs start without a window system | [`platform_console.c`](../src/egl/drivers/dri2/platform_console.c) |
| Static libraries | A console program links the driver into itself | [`build-support/orbis/portlib`](../build-support/orbis/portlib) |
| Checks on Linux | Build the driver and compare its command streams without a console | [`host-build.sh`](../build-support/orbis/host-build.sh) |

## What we changed in Mesa

The new files have about 4,000 lines. In Mesa's own files, about 750 lines are added in 52 files. The
changes that matter most:

| Change | Reason |
|---|---|
| No `FLAT` instructions, no CMASK, linear 3D images | Each of these hangs the PS4's GPU |
| Conditional rendering without `SET_PREDICATION` | The packet hangs the PS4's command processor |
| Vertex data is read with natural alignment | The PS4 reads wrong data otherwise |
| Geometry shader rings of 4 MiB | The PS4 ignores the size that the driver sets |
| Geometry shaders always use NGG | The PS5's GPU needs it |
| Shader cache with plain files | The default cache could not set the size of its index file |
| zink draws to a headless surface | A console has a display but no window system |

Some fixes are not about consoles and help any system. For example, addresses of scratch memory and of ray tracing nodes
no longer assume the high half of the address space.

To see every change, [compare this branch with Mesa 26.3.3](https://github.com/orbkit-dev/mesa-ps/compare/fdf425f62482414d8de33b623f2519819b5cb6a0...console-26.3). Each commit message
says why the change is needed.

## Known limits

- PS5: transform feedback after a geometry shader captures nothing. All 29 failures above are this.
- PS4: some changes above are workarounds, and the real cause of the hang is not known.
- PS4: no ray queries.

## Building

The option is `-Dplatforms=console`. A build for a console also needs a console toolchain, which is not in this
repository.

On x86_64 Linux with [nix](https://nixos.org), you can build the driver and run the checks without a console:

```sh
build-support/orbis/host-build.sh
```

[`build-support/orbis/README.md`](../build-support/orbis/README.md) has the details.

## Licence and credits

Almost all of this code is the work of the Mesa developers. The fork keeps
[Mesa's licences](https://docs.mesa3d.org/license.html), and the code it adds is MIT.

Please report problems with the PS4 or the PS5 here, not to Mesa. Mesa's own introduction is in
[`README.rst`](../README.rst).
