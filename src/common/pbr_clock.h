#ifndef PBR_CLOCK_H
#define PBR_CLOCK_H

#include <stddef.h>
#include <sys/time.h>

/* Wall clock in milliseconds, for timing reports only. */
static inline double pbr_now_ms(void)
{
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (double)tv.tv_sec * 1000.0 + (double)tv.tv_usec / 1000.0;
}

#endif
