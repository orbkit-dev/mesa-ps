/*
 * The falsifier for the OrbisMesa portlib package, GL side.
 *
 * This translation unit is a CONSUMER's: it is compiled with whatever find_package(OrbisMesa) handed
 * it, out of a project that cannot see the Mesa checkout or its build tree. Nothing here is ever
 * executed - there is no console in a package test - and the link IS the test, exactly as
 * build-support/orbis/tools/glprobe.c says of itself.
 *
 * ⚠ THE SEQUENCE IS glprobe.c's SEQUENCE, NOT AN ARBITRARY ONE, and copying it is the point. Calling
 * eglGetDisplay alone would leave platform_orbis.c's surface, context and swap paths - most of the
 * file - unreferenced, and an unreferenced member of an archive is a member the linker never has to
 * resolve. Each call below drags in one more link of the chain the group has to close:
 *
 *     eglGetDisplay -> eglInitialize -> eglChooseConfig -> eglCreateWindowSurface
 *                   -> eglCreateContext -> eglMakeCurrent -> glClear -> eglSwapBuffers
 *
 * so the ~30 egl* symbols that libEGL.a defines, the GLES entry points that libGLESv2.a defines, and
 * the mapi dispatch and DRI frontend inside libgallium that both of them call through, all have to be
 * present and mutually resolved. That mutual resolution is the archive group, and the archive group is
 * the one thing a consumer cannot express for itself - which is why it has to come out of the package.
 *
 * ⚠ <GLES/gl.h> IS INCLUDED BECAUSE THE SDK DOES NOT SHIP IT. $OO_PS4_TOOLCHAIN/include has EGL/,
 * GLES2/ and KHR/ - Piglet's copies of them, a different GL stack - and no GLES/, GLES3/ or vulkan/ at
 * all. So a TU that compiles this include has been given Mesa's include tree by the package; with only
 * the toolchain's -isystem directories it does not compile at all. The EGL and GLES2 headers alone
 * would NOT have proved it, because Piglet's are the same Khronos files at an older generation date
 * and no macro distinguishes them - run-package-test.sh checks the RESOLVED PATH of EGL/egl.h in the
 * build's own depend file for that half, rather than trusting a preprocessor test that cannot tell.
 */

/* ⚠ stddef.h FOR NULL, WHICH THE KHRONOS HEADERS DO NOT PULL IN. Neither EGL/egl.h nor GLES2/gl2.h
 * includes it - egl.h gets its types from KHR/khrplatform.h and gl2.h from GLES2/gl2platform.h, and
 * neither is allowed to drag in a libc header. Mesa's own glprobe.c happens to include <stdio.h> for
 * its printf and gets NULL that way, which is why this only shows up in a TU that does not print. */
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
