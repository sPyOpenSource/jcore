#ifndef MINIC_H
#define MINIC_H

#include "types.h"

struct _fpreg {
	unsigned short significand[4];
	unsigned short exponent;
};

struct _fpstate {
	unsigned long cw, sw, tag, ipoff, cssel, dataoff, datasel;
	struct _fpreg _st[8];
	unsigned long status;
};

/*struct sigcontext {
	unsigned short gs, __gsh;
	unsigned short fs, __fsh;
	unsigned short es, __esh;
	unsigned short ds, __dsh;
	unsigned long edi;
	unsigned long esi;
	unsigned long ebp;
	unsigned long esp;
	unsigned long ebx;
	unsigned long edx;
	unsigned long ecx;
	unsigned long eax;
	unsigned long trapno;
	unsigned long err;
	unsigned long eip;
	unsigned short cs, __csh;
	unsigned long eflags;
	unsigned long esp_at_signal;
	unsigned short ss, __ssh;
	struct _fpstate *fpstate;
	unsigned long oldmask;
	unsigned long cr2;
};*/


typedef int bool_t;


#define __va_size(type) ((sizeof(type)+3) & ~0x3)

typedef char *va_list;

#define	va_start(pvar, lastarg)		   	((pvar) = (char*)(void*)&(lastarg) + __va_size(lastarg))
#define	va_end(pvar)
#define	va_arg(pvar,type)			\
	((pvar) += __va_size(type),		\
	 *((type *)((pvar) - __va_size(type))))

#ifdef LOG_PRINTF
extern int printf2mem;
#endif

// Prototypes
struct multiboot_module *multiboot_get_module();
int multiboot_has_option(const char *option);
struct multiboot_framebuffer;
struct multiboot_framebuffer *multiboot_get_framebuffer();
int strncmp(const char *s1, const char *s2, size_t n);
int vprintf(const char *fmt, va_list args);
char *strncpy(char *to, const char *from, size_t count);

/* The rest of the C library in arch/minic.c */
long strtol(const char *nptr, char **endptr, int base);
unsigned long strtoul(const char *p, char **out_p, int base);
long atol(const char *str);
double strtod(const char *s, char **p);
size_t strlen(const char *string);
char *strcpy(char *to, const char *from);
char *strcat(char *s, const char *add);
int strcmp(const char *s1, const char *s2);
char *strchr(const char *s, int c);
char *strtok(char *s, const char *delim);
char *getenv(const char *name);
void *memset(void *tov, int c, size_t len);
void *memset16(void *tov, int c, size_t len);
void *memcpy(void *tov, const void *fromv, size_t length);
int sprintf(char *str, char const *fmt, ...);
int snprintf(char *str, int n, const char *fmt, ...);
int vsprintf(char *buf, const char *fmt, va_list args);
int isdigit(int d);
int isspace(int c);
int getchar(void);

#ifdef NO_PRINTF
static inline int printf(const char *fmt, ...)
{
}
#else
int printf(const char *fmt, ...);
#endif

#ifndef ASSEMBLER
/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
void pc_reset(void);
void printstr(char *str, u4_t u, int base);
#endif

#endif
