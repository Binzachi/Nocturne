#ifndef NOCTURNE_RUNTIME_H
#define NOCTURNE_RUNTIME_H
#include "abi.h"
int n_main(int argc, char *const argv[]);
[[noreturn]] void n_exit(int status);
long n_write(unsigned fd, const char *text, size_t size);
long n_text(unsigned fd, const char *text);
long n_number(unsigned fd, unsigned long value);
long n_error(const char *operation, long result);
size_t n_length(const char *text);
bool n_equal(const char *a, const char *b);
long n_wait(long pid, int *status);
long n_signal(int signal, bool ignore);
#endif
