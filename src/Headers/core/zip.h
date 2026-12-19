#ifndef ZIP_H
#define ZIP_H

typedef struct {
	char filename[80];
	jint uncompressed_size;
	jint compression_method;
	char *data;
	jint isDirectory;
} zipentry;

/* Prototypes */
void zip_init(char *zipstart, jint ziplen);
void check_dirbuf(const char *label);
static jint makeword(char *b, int offset);
static jint makelong(char *b, int offset);
static char *makestring(char *buf, char *b, int offset, int len);

#ifndef ASSEMBLER
/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
int zip_next_entry(zipentry * entry);
void zip_reset(void);
#endif

#endif
