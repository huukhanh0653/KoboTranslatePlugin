#include <sys/time.h>

long now_ms() {
    struct timeval tv {};
    gettimeofday(&tv, nullptr);
    return static_cast<long>(tv.tv_sec) * 1000L + static_cast<long>(tv.tv_usec) / 1000L;
}