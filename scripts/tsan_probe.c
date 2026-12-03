#include <pthread.h>

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static int value;

static void *increment(void *unused)
{
    (void)unused;
    if (pthread_mutex_lock(&mutex) != 0) return (void *)1;
    ++value;
    if (pthread_mutex_unlock(&mutex) != 0) return (void *)1;
    return NULL;
}

int main(void)
{
    pthread_t thread;
    void *result;
    if (pthread_create(&thread, NULL, increment, NULL) != 0) return 1;
    if (pthread_join(thread, &result) != 0) return 1;
    if (pthread_mutex_destroy(&mutex) != 0) return 1;
    return result != NULL || value != 1;
}
