/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Three GLES2 frames through EGL, zink and RADV, ending in three presents. Pixels are not checked:
 * a host build executes nothing. Exits non-zero on any EGL or GL error, or if the renderer is not zink.
 *
 * Link it with libvulkan_radeon.so: zink takes vk_icdGetInstanceProcAddr from the program, as on the console.
 */
#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void
need(int ok, const char *what)
{
   if (!ok) {
      printf("glframe: FAILED - %s, egl 0x%x\n", what, eglGetError());
      exit(1);
   }
}

static void
attach(GLuint prog, GLenum type, const char *src)
{
   GLint ok = 0;
   const GLuint s = glCreateShader(type);
   glShaderSource(s, 1, &src, NULL);
   glCompileShader(s);
   glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
   need(ok, "glCompileShader");
   glAttachShader(prog, s);
}

int
main(void)
{
   const EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
   need(eglInitialize(dpy, NULL, NULL), "eglInitialize");
   need(eglBindAPI(EGL_OPENGL_ES_API), "eglBindAPI");
   const EGLint want[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE};
   EGLConfig cfg;
   EGLint n = 0;
   need(eglChooseConfig(dpy, want, &cfg, 1, &n) && n == 1, "eglChooseConfig");
   const EGLSurface surf = eglCreateWindowSurface(dpy, cfg, (EGLNativeWindowType)1, NULL);
   need(surf != EGL_NO_SURFACE, "eglCreateWindowSurface");
   const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
   const EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, version);
   need(ctx != EGL_NO_CONTEXT, "eglCreateContext");
   need(eglMakeCurrent(dpy, surf, surf, ctx), "eglMakeCurrent");

   const char *const renderer = (const char *)glGetString(GL_RENDERER);
   printf("glframe: %s, %s\n", renderer, (const char *)glGetString(GL_VERSION));
   need(renderer && strstr(renderer, "zink"), "the renderer is not zink");

   const GLuint prog = glCreateProgram();
   attach(prog, GL_VERTEX_SHADER,
          "attribute vec2 pos; varying vec2 v; void main() { v = pos; gl_Position = vec4(pos, 0.0, 1.0); }");
   attach(prog, GL_FRAGMENT_SHADER,
          "precision mediump float; varying vec2 v; uniform float t; void main() { gl_FragColor = vec4(v, t, 1.0); }");
   glBindAttribLocation(prog, 0, "pos");
   glLinkProgram(prog);
   GLint ok = 0;
   glGetProgramiv(prog, GL_LINK_STATUS, &ok);
   need(ok, "glLinkProgram");
   glUseProgram(prog);

   static const GLfloat tri[] = {-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f};
   GLuint vbo;
   glGenBuffers(1, &vbo);
   glBindBuffer(GL_ARRAY_BUFFER, vbo);
   glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
   glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
   glEnableVertexAttribArray(0);

   for (int frame = 0; frame < 3; frame++) {
      glClearColor(0.0f, 0.0f, 0.25f * frame, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      glUniform1f(glGetUniformLocation(prog, "t"), 0.25f * frame);
      glDrawArrays(GL_TRIANGLES, 0, 3);
      need(glGetError() == GL_NO_ERROR, "glDrawArrays");
      need(eglSwapBuffers(dpy, surf), "eglSwapBuffers");
   }
   glFinish();
   eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
   eglDestroySurface(dpy, surf);
   eglDestroyContext(dpy, ctx);
   eglTerminate(dpy);
   printf("glframe: 3 frames done\n");
   return 0;
}
