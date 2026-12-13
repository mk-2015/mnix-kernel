#pragma once

#include <stdarg.h>

int k_vsnprintf(char *str, size_t size, const char *fmt, va_list ap);
void *k_memcpy(void *dest, const void *src, size_t n);
void *k_memset(void *s, uint64_t c, size_t n);
void *k_memmove(void *dest, const void *src, size_t n);
int k_memcmp(const void *s1, const void *s2, size_t n);
size_t k_strlen(const char *str);
int k_strcmp(const char *s1, const char *s2);
int k_strncmp(const char *s1, const char *s2, size_t n);
char *k_strcpy(char *dest, const char *src);
char *k_strcat(char *dest, const char *src);
char *k_strchr(const char *s, int c);
char *k_strrchr(const char *s, int c);
char *k_strstr(const char *haystack, const char *needle);
char *k_strtok(const char *str, const char *delim, char **saveptr);
char *utoa(unsigned int value, char *str, int base);
char *itoa(int value, char *str, int base);
long strtol(const char *restrict nptr, char **restrict endptr, int base);
long atol(const char *nptr);
char *k_strncpy(char *dst, const char *src, size_t n);
int atoi(const char *nptr);
void* get_rsdp_pointer(void);

#define strcmp k_strcmp
#define strncmp k_strncmp
#define strlen k_strlen
#define strcpy k_strcpy
#define strcat k_strcat
#define strchr k_strchr
#define strrchr k_strrchr
#define strstr k_strstr
#define strncpy k_strncpy