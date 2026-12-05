#ifndef _STDIO_H
#define _STDIO_H
#include <stddef.h>
#include <stdarg.h>
#define EOF (-1)
#define BUFSIZ 4096
typedef struct _FILE FILE;
extern FILE *stdin, *stdout, *stderr;
FILE *fopen(const char *, const char *); int fclose(FILE *); int fflush(FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *); size_t fread(void *, size_t, size_t, FILE *);
int fputc(int, FILE *); int putc(int, FILE *); int putchar(int); int fputs(const char *, FILE *);
int fgetc(FILE *); int getc(FILE *); int getchar(void); char *fgets(char *, int, FILE *);
int ungetc(int, FILE *); int feof(FILE *); int ferror(FILE *); int fileno(FILE *);
int puts(const char *);
ssize_t getline(char **, size_t *, FILE *);
int printf(const char *, ...); int fprintf(FILE *, const char *, ...);
int snprintf(char *, size_t, const char *, ...); int sprintf(char *, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list); int vfprintf(FILE *, const char *, va_list);
int vprintf(const char *, va_list);
void perror(const char *);
int rename(const char *, const char *); int remove(const char *);
#endif
