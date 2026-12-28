// Real EGL smoke test: initializes EGL on the system driver, creates a pbuffer
// surface + context, calls eglSwapBuffers several times, and exits normally.
#define _DEFAULT_SOURCE
#include <EGL/egl.h>
#include <stdio.h>
#include <time.h>

int main(void) {
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY) {
        printf("skip: no EGL display\n");
        return 77;
    }
    EGLint major = 0, minor = 0;
    if (!eglInitialize(dpy, &major, &minor)) {
        printf("skip: eglInitialize failed\n");
        return 77;
    }
    EGLint cfg_attrs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_NONE,
    };
    EGLConfig cfg;
    EGLint num_cfg = 0;
    if (!eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &num_cfg) || num_cfg < 1) {
        eglTerminate(dpy);
        printf("skip: no EGL pbuffer config\n");
        return 77;
    }
    EGLint pb_attrs[] = {EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE};
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, pb_attrs);
    if (surf == EGL_NO_SURFACE) {
        eglTerminate(dpy);
        printf("skip: eglCreatePbufferSurface failed\n");
        return 77;
    }
    EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    if (ctx == EGL_NO_CONTEXT) {
        eglDestroySurface(dpy, surf);
        eglTerminate(dpy);
        printf("skip: eglCreateContext failed\n");
        return 77;
    }
    if (!eglMakeCurrent(dpy, surf, surf, ctx)) {
        eglDestroyContext(dpy, ctx);
        eglDestroySurface(dpy, surf);
        eglTerminate(dpy);
        printf("skip: eglMakeCurrent failed\n");
        return 77;
    }
    struct timespec ts = {0, 3000000L};
    const int frames = 30;
    for (int i = 0; i < frames; ++i) {
        eglSwapBuffers(dpy, surf);
        nanosleep(&ts, NULL);
    }
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(dpy, ctx);
    eglDestroySurface(dpy, surf);
    eglTerminate(dpy);
    printf("egl smoke ok (EGL %d.%d)\n", major, minor);
    return 0;
}
