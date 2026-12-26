/* Host stand-in for libc370's <mvs/recovery.h> and the two SDWA fields a
** recovery routine uses (<ibm/mvs/ihasdwa.h>). */
#ifndef HOSTSHIM_MVS_RECOVERY_H
#define HOSTSHIM_MVS_RECOVERY_H
typedef struct sdwa SDWA;
struct sdwa {
    void           *SDWAPARM;
    char            SDWARCDE;
};
#define SDWACWT         0
typedef enum estae_op {
    ESTAE_CREATE,
    ESTAE_OVERLAY,
    ESTAE_DELETE
} ESTAE_OP;
extern int __estae(ESTAE_OP op, void *fp, void *udata);
#endif
