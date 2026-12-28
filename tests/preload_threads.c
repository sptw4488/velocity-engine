#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <time.h>

extern void glXSwapBuffers(void* dpy, unsigned long drawable);

static void* worker(void* arg) {
    (void)arg;
    for (int i = 0; i < 200; ++i) {
        glXSwapBuffers(0, 0);
        struct timespec ts = {0, 100000L};
        nanosleep(&ts, NULL);
    }
    return NULL;
}

int main(void) {
    pthread_t threads[4];
    for (int i = 0; i < 4; ++i) pthread_create(&threads[i], NULL, worker, NULL);
    for (int i = 0; i < 4; ++i) pthread_join(threads[i], NULL);
    return 0;
}
