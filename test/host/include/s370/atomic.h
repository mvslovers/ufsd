/* Host stand-in for libc370's <s370/atomic.h>.  The host tests run one task,
** so a plain compare and a plain store give the CS semantics the code under
** test relies on: __cas() returns 0 when it stored new_value, else loads the
** current value into *expect and returns 1. */
#ifndef HOSTSHIM_ATOMIC_H
#define HOSTSHIM_ATOMIC_H

static inline int
__cas(unsigned *mem, unsigned *expect, unsigned new_value)
{
    if (*mem == *expect) {
        *mem = new_value;
        return 0;
    }
    *expect = *mem;
    return 1;
}

static inline unsigned
__uinc(void *mem)
{
    unsigned old = *(unsigned *)mem;

    *(unsigned *)mem = old + 1U;
    return old;
}

static inline unsigned
__udec(void *mem)
{
    unsigned old = *(unsigned *)mem;

    *(unsigned *)mem = old - 1U;
    return old;
}

#endif
