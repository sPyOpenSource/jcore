#ifndef SYMFIND_H
#define SYMFIND_H

char *findCoreSymbol(jint addr);
u4_t sizeCoreSymbol(const char *name);
char *addrCoreSymbol(const char *name);
void printCoreSymbolInformation(char *name);

#ifndef ASSEMBLER
/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
int in_portalcall(u4_t * eip);
#endif

#endif				/* SYMFIND_H */
