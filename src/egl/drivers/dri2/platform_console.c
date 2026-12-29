/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * EGL on a console: zink draws, and the one window is the whole display.
 */

#include <stdlib.h>
#include <string.h>

#include "dri_screen.h"
#include "dri_util.h"
#include "egl_dri2.h"
#include "kopper_interface.h"

/* The swapchain opens the display after the window surface exists, so the size cannot be asked for here. */
#define CONSOLE_DISPLAY_WIDTH  1920
#define CONSOLE_DISPLAY_HEIGHT 1080

static_assert(sizeof(struct kopper_vk_surface_create_storage) >= sizeof(VkHeadlessSurfaceCreateInfoEXT), "");

static void
console_set_surface_create_info(void *draw, struct kopper_loader_info *info)
{
   struct dri2_egl_surface *dri2_surf = draw;

   /* kopper takes a drawable without a structure type for a pbuffer. */
   if (dri2_surf->base.Type != EGL_WINDOW_BIT)
      return;

   info->bos.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT;
   info->has_alpha = 0;
   info->initial_swap_interval = 1;
}

static void
console_get_drawable_info(struct dri_drawable *draw, int *w, int *h, void *loader_private)
{
   struct dri2_egl_surface *dri2_surf = loader_private;

   *w = dri2_surf->base.Width;
   *h = dri2_surf->base.Height;
}

static unsigned
console_get_capability(void *loader_private, enum dri_loader_cap cap)
{
   return cap == DRI_LOADER_CAP_RGBA_ORDERING;
}

static const __DRIkopperLoaderExtension console_kopper_loader_extension = {
   .SetSurfaceCreateInfo = console_set_surface_create_info,
   .GetDrawableInfo = console_get_drawable_info,
   .getCapability = console_get_capability,
};

static const struct dri_loader_funcs console_loader_funcs = {
   .image_lookup = &image_lookup_extension,
   .kopper = &console_kopper_loader_extension,
};

static _EGLSurface *
console_create_surface(_EGLDisplay *disp, EGLint type, _EGLConfig *conf, void *native_window, const EGLint *attrib_list)
{
   struct dri2_egl_display *dri2_dpy = dri2_egl_display(disp);
   struct dri2_egl_surface *dri2_surf = calloc(1, sizeof(*dri2_surf));

   if (!dri2_surf) {
      _eglError(EGL_BAD_ALLOC, "eglCreateSurface");
      return NULL;
   }

   if (!dri2_init_surface(&dri2_surf->base, disp, type, conf, attrib_list, false, native_window))
      goto fail;

   if (type == EGL_WINDOW_BIT) {
      dri2_surf->base.Width = CONSOLE_DISPLAY_WIDTH;
      dri2_surf->base.Height = CONSOLE_DISPLAY_HEIGHT;
   }

   const struct dri_config *config = dri2_get_dri_config(dri2_egl_config(conf), type, dri2_surf->base.GLColorspace);
   if (!config) {
      _eglError(EGL_BAD_MATCH, "Unsupported surfacetype/colorspace configuration");
      goto fail;
   }

   if (!dri2_create_drawable(dri2_dpy, config, dri2_surf, dri2_surf))
      goto fail;

   return &dri2_surf->base;

fail:
   free(dri2_surf);
   return NULL;
}

/* There is nothing a native window could name. EGL itself refuses a NULL one, so programs pass any other value. */
static _EGLSurface *
console_create_window_surface(_EGLDisplay *disp, _EGLConfig *conf, void *native_window, const EGLint *attrib_list)
{
   return console_create_surface(disp, EGL_WINDOW_BIT, conf, native_window, attrib_list);
}

static _EGLSurface *
console_create_pbuffer_surface(_EGLDisplay *disp, _EGLConfig *conf, const EGLint *attrib_list)
{
   return console_create_surface(disp, EGL_PBUFFER_BIT, conf, NULL, attrib_list);
}

static EGLBoolean
console_destroy_surface(_EGLDisplay *disp, _EGLSurface *surf)
{
   struct dri2_egl_surface *dri2_surf = dri2_egl_surface(surf);

   driDestroyDrawable(dri2_surf->dri_drawable);
   dri2_fini_surface(surf);
   free(dri2_surf);

   return EGL_TRUE;
}

static EGLBoolean
console_swap_buffers(_EGLDisplay *disp, _EGLSurface *surf, const EGLint *rects, EGLint n_rects)
{
   kopperSwapBuffers(dri2_egl_surface(surf)->dri_drawable, __DRI2_FLUSH_CONTEXT | __DRI2_FLUSH_INVALIDATE_ANCILLARY,
                     n_rects, rects);

   return EGL_TRUE;
}

static EGLint
console_query_buffer_age(_EGLDisplay *disp, _EGLSurface *surf)
{
   return kopperQueryBufferAge(dri2_egl_surface(surf)->dri_drawable);
}

static const struct dri2_egl_display_vtbl console_display_vtbl = {
   .create_window_surface = console_create_window_surface,
   .create_pbuffer_surface = console_create_pbuffer_surface,
   .destroy_surface = console_destroy_surface,
   .create_image = dri2_create_image_khr,
   .swap_buffers = console_swap_buffers,
   .query_buffer_age = console_query_buffer_age,
};

EGLBoolean
dri2_initialize_console(_EGLDisplay *disp)
{
   struct dri2_egl_display *dri2_dpy = dri2_egl_display(disp);

   dri2_dpy->driver_name = strdup("zink");
   if (!dri2_dpy->driver_name)
      return _eglError(EGL_BAD_ALLOC, "eglInitialize");

   dri2_detect_swrast_kopper(disp);
   if (!dri2_dpy->kopper)
      return _eglError(EGL_NOT_INITIALIZED, "this platform needs kopper");

   dri2_dpy->loader_funcs = &console_loader_funcs;

   if (!dri2_create_screen(disp))
      return _eglError(EGL_NOT_INITIALIZED, "failed to create screen");

   /* Without DRM the only device EGL knows is the software one. */
   if (!dri2_setup_device(disp, EGL_TRUE))
      return _eglError(EGL_NOT_INITIALIZED, "failed to set up the device");

   dri2_setup_screen(disp);

   for (unsigned i = 0; dri2_dpy->driver_configs[i]; i++) {
      const struct gl_config *config = (const struct gl_config *)dri2_dpy->driver_configs[i];

      /* The display scans out nothing else, and kopper does not ask the surface for its formats. */
      if (util_format_linear(config->color_format) == PIPE_FORMAT_R8G8B8A8_UNORM)
         dri2_add_config(disp, dri2_dpy->driver_configs[i], EGL_WINDOW_BIT | EGL_PBUFFER_BIT, NULL);
   }

   dri2_dpy->vtbl = &console_display_vtbl;

   return EGL_TRUE;
}
