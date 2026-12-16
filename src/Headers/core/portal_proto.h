/********************************************************************************
 * Portal handling
 * Copyright 1998-2002 Michael Golm
 *******************************************************************************/

#ifndef PORTAL_PROTO_H
#define PORTAL_PROTO_H

#ifndef ASSEMBLER

#include "core/load.h"
#include "core/thread.h"
#include "core/domain.h"
#include "core/load.h"
#include "core/classes.h"

Proxy *createDEPProxy(ClassDesc * depClass, DEPDesc * target);
void installVtables(DomainDesc * domain, ClassDesc * c,
		    MethodInfoDesc * methods, int numMethods,
		    ClassDesc * cl);
ClassDesc *createSubClassDesc(DomainDesc * domain, ClassDesc * cl,
			      MethodInfoDesc * methods, int numMethods,
			      char *name);
DEPDesc *findDEPByName(char *name, jint namelen);


jint send_msg(DEPDesc ** dep);

/*
ThreadDesc *recv_msg(DEPDesc *dep);
void repl_msg(ThreadDesc *replyTo, DEPDesc *dep, jint value);
*/


#ifdef NEW_PORTALCALL
struct ServiceThreadPool_s;
//void receive_portalcall(struct ServiceThreadPool_s* pool);
void receive_portalcall(u4_t poolIndex);
#else
void receive_portalcall(u4_t serviceIndex);
#endif
jint send_portalcall(jint methodIndex, jint numParams, jint ** paramlist);

/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
Proxy *portal_auto_promo(DomainDesc * domain, ObjectDesc * obj);
Proxy *lookupPortal(char *name);
char *restartCopy(void);	/* the copy must be restarted: returns (char *) 0xffffffff */

#endif				/*ASSEMBLER */

#ifndef ASSEMBLER
/* Defined in the .c files of this module; declared here so that callers
   do not get an implicit int declaration. */
void addToRefTable(ObjectDesc * src, ObjectDesc * dst);
void reinit_service_thread(struct ThreadDesc_s *sender);
void service_decRefcount(DomainDesc * domain, u4_t index);
void service_incRefcount(DEPDesc * p);
#endif

#endif
