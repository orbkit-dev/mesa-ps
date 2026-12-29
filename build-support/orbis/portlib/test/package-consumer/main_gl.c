/*
 * A window, a context and a frame: it is only linked, and needs every archive of the group. The toolchain has no
 * GLES/gl.h, so including it proves that the headers are Mesa's.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stddef.h>

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <GLES/gl.h>

int main(int argc, char *argv[])
{
    EGLDisplay dpy;
    EGLSurface surf;
    EGLContext ctx;
    EGLConfig cfg;
    EGLint ncfg = 0;
    EGLint major = 0, minor = 0;
    static const EGLint cfg_attrs[] = {
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_NONE
    };
    static const EGLint ctx_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };

    (void)argc;
    (void)argv;

    dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY)
        return 1;
    if (!eglInitialize(dpy, &major, &minor))
        return 2;
    if (!eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &ncfg) || ncfg < 1)
        return 3;
    surf = eglCreateWindowSurface(dpy, cfg, (EGLNativeWindowType)0, NULL);
    if (surf == EGL_NO_SURFACE)
        return 4;
    ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    if (ctx == EGL_NO_CONTEXT)
        return 5;
    if (!eglMakeCurrent(dpy, surf, surf, ctx))
        return 6;

    /* The GLES entry points, one per entry-point library: glClear and glGetString are in
     * libGLESv2.a, glLoadIdentity is in libGLESv1_CM.a, and all three dispatch through the mapi
     * tables that libgallium carries. */
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (glGetString(GL_VERSION) == NULL)
        return 7;
    glLoadIdentity();

    eglSwapBuffers(dpy, surf);
    eglTerminate(dpy);
    return 0;
}
