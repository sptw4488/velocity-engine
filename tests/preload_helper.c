#define _POSIX_C_SOURCE 200809L
#include <time.h>

extern void glXSwapBuffers(void* dpy, unsigned long drawable);

int main(void) {
    for (int i = 0; i < 20; ++i) {
        glXSwapBuffers(0, 0);
        struct timespec ts = {0, 1000000L};
        nanosleep(&ts, NULL);
    }
    return 0;
}
