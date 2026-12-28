/* Minimal fake GLX provider so LD_PRELOAD interposition can be tested without X11. */
__attribute__((visibility("default"))) void glXSwapBuffers(void* dpy, unsigned long drawable) {
    (void)dpy;
    (void)drawable;
}
