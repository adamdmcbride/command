extern int __cxa_atexit(void (*)(void*), void*, void*);
extern void __cxa_finalize(void*) __attribute__((weak));
__attribute__((visibility("hidden"), weak)) void* __dso_handle = &__dso_handle;
__attribute__((visibility("hidden"))) int atexit(void (*f)(void)) { return __cxa_atexit((void (*)(void*))f, 0, &__dso_handle); }
__attribute__((destructor)) static void finalize(void) { if (__cxa_finalize) __cxa_finalize(&__dso_handle); }
