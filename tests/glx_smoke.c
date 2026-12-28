// Real GLX smoke test: creates an X11 window, GLX context on the system driver,
// renders a few frames with glXSwapBuffers, and exits normally so the preload
// instrumentation can flush its report at exit.
#define _DEFAULT_SOURCE
#include <GL/gl.h>
#include <GL/glx.h>
#include <X11/Xlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(void) {
    Display* dpy = XOpenDisplay(NULL);
    if (!dpy) {
        printf("skip: cannot open X display\n");
        return 77;
    }
    int screen = DefaultScreen(dpy);
    static int attrs[] = {GLX_RGBA, GLX_DEPTH_SIZE, 16, GLX_DOUBLEBUFFER, None};
    XVisualInfo* vi = glXChooseVisual(dpy, screen, attrs);
    if (!vi) {
        XCloseDisplay(dpy);
        printf("skip: no suitable GLX visual\n");
        return 77;
    }
    Window root = RootWindow(dpy, vi->screen);
    Colormap cmap = XCreateColormap(dpy, root, vi->visual, AllocNone);
    XSetWindowAttributes swa;
    swa.colormap = cmap;
    swa.event_mask = ExposureMask | StructureNotifyMask;
    Window win = XCreateWindow(dpy, root, 0, 0, 128, 128, 0, vi->depth, InputOutput,
                               vi->visual, CWColormap | CWEventMask, &swa);
    XMapWindow(dpy, win);
    GLXContext ctx = glXCreateContext(dpy, vi, NULL, True);
    if (!ctx) {
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
        printf("skip: glXCreateContext failed\n");
        return 77;
    }
    if (!glXMakeCurrent(dpy, win, ctx)) {
        glXDestroyContext(dpy, ctx);
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
        printf("skip: glXMakeCurrent failed\n");
        return 77;
    }
    glClearColor(0.1f, 0.2f, 0.3f, 1.0f);
    struct timespec ts = {0, 3000000L};
    const int frames = 30;
    for (int i = 0; i < frames; ++i) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glXSwapBuffers(dpy, win);
        XSync(dpy, False);
        nanosleep(&ts, NULL);
    }
    glXMakeCurrent(dpy, None, NULL);
    glXDestroyContext(dpy, ctx);
    XDestroyWindow(dpy, win);
    XFreeColormap(dpy, cmap);
    XFree(vi);
    XCloseDisplay(dpy);
    printf("glx smoke ok\n");
    return 0;
}
