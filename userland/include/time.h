#ifndef _TIME_H
#define _TIME_H
#include <sys/types.h>
struct timespec { long tv_sec, tv_nsec; };
time_t time(time_t *);
int nanosleep(const struct timespec *, struct timespec *);
#endif
