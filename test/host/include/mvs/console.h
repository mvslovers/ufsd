/* Host stand-in for libc370's <mvs/console.h>: opaque pointer targets only. */
#ifndef HOSTSHIM_MVS_CONSOLE_H
#define HOSTSHIM_MVS_CONSOLE_H
typedef struct cib CIB;

/* what UFSD#C main() reads of the console interface (TSTUFSST) */
typedef struct com COM;
struct com {
    unsigned        *comecbpt;
};
extern COM *__gtcom(void);
extern int  __cibset(unsigned count);
extern CIB *__cibget(void);
extern int  __cibdel(CIB *cib);
#endif
