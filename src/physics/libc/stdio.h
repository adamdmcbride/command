#pragma once
#include <stddef.h>
#include <stdarg.h>
typedef struct FILE FILE; extern FILE*stderr,*stdout; int printf(const char*,...);int fprintf(FILE*,const char*,...);int snprintf(char*,size_t,const char*,...);int vsnprintf(char*,size_t,const char*,va_list);FILE*fopen(const char*,const char*);int fclose(FILE*);size_t fread(void*,size_t,size_t,FILE*);size_t fwrite(const void*,size_t,size_t,FILE*);int fseek(FILE*,long,int);long ftell(FILE*);int vfprintf(FILE*,const char*,va_list);int puts(const char*);int putchar(int);int fputs(const char*,FILE*);int fputc(int,FILE*);int fscanf(FILE*,const char*,...);int vprintf(const char*,va_list);int fflush(FILE*);
#define SEEK_SET 0
#define SEEK_END 2
