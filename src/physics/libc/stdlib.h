#pragma once
#include <stddef.h>
void*malloc(size_t);void free(void*);void*aligned_alloc(size_t,size_t);int posix_memalign(void**,size_t,size_t);void exit(int);void abort(void);int abs(int);
