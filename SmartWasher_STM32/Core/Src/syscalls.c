/* syscalls.c - hàm hệ thống tối thiểu cho newlib (STM32CubeMX cũng sinh file này) */
#include <sys/stat.h>
#include <errno.h>
#include <stdint.h>

extern char _end;

/* Minimal heap allocator required by newlib-nano's stdio implementation. */
void *_sbrk(int incr)
{
  static char *heap_end;
  char *previous_heap_end;
  char *stack_pointer;

  __asm volatile ("mov %0, sp" : "=r" (stack_pointer));
  if (heap_end == 0)
    heap_end = &_end;

  previous_heap_end = heap_end;
  if (incr < 0 || heap_end + incr > stack_pointer - 256)
  {
    errno = ENOMEM;
    return (void *)-1;
  }

  heap_end += incr;
  return previous_heap_end;
}

int _close(int f) { (void)f; return -1; }
int _lseek(int f, int p, int d) { (void)f; (void)p; (void)d; return 0; }
int _read(int f, char *p, int n) { (void)f; (void)p; (void)n; return 0; }
int _write(int f, char *p, int n) { (void)f; (void)p; return n; }
int _fstat(int f, struct stat *s) { (void)f; s->st_mode = S_IFCHR; return 0; }
int _isatty(int f) { (void)f; return 1; }
int _getpid(void) { return 1; }
int _kill(int p, int s) { (void)p; (void)s; errno = EINVAL; return -1; }
void _exit(int s) { (void)s; while (1) { } }
