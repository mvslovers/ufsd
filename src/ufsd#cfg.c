/* UFSD#CFG.C - Parmlib Configuration Parser
**
** AP-3a: Read and parse SYS1.PARMLIB(UFSDPRMx) via DD:UFSDPRM.
**
** Config syntax (comments delimited by slash-star, or a leading '#'):
**   ROOT   DSN(SYS1.UFSD.ROOT) BLKSIZE(4096) BLKBUF(8) CGBUF(8)
**   SVC    NUMBER(238)
**   MOUNT  DSN(HTTPD.WEBROOT)  PATH(/www) MODE(RO)
**   MOUNT  DSN(USER.HOME)      PATH(/u/USER) MODE(RW) OWNER(USER)
**
** ufsd_cfg_read   read config from DD:UFSDPRM
** ufsd_cfg_free   give back the MOUNT statements it kept
*/

#include "ufsd.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <mvs/wto.h>

/* ============================================================
** parse_param
**
** Extract value from KEY(value) in a line.
** Returns 1 if found, 0 if not.  Copies at most outlen-1 chars.
** ============================================================ */
static int
parse_param(const char *line, const char *key, char *out, unsigned outlen)
{
    const char *p;
    const char *end;
    unsigned    klen;
    unsigned    vlen;

    klen = strlen(key);
    p = line;

    for (;;) {
        p = strstr(p, key);
        if (!p) return 0;
        /* Must be followed by '(' */
        if (p[klen] != '(') { p += klen; continue; }
        /* Must be preceded by whitespace or start of line */
        if (p != line && !isspace((unsigned char)p[-1]))
            { p += klen; continue; }
        break;
    }

    p += klen + 1;  /* skip KEY( */
    end = strchr(p, ')');
    if (!end) return 0;

    vlen = (unsigned)(end - p);
    if (vlen >= outlen) vlen = outlen - 1U;
    memcpy(out, p, vlen);
    out[vlen] = '\0';
    return 1;
}

/* ============================================================
** parse_size
**
** Convert size string to bytes.  Supports K and M suffix.
** "1M" = 1048576, "500K" = 512000, "256" = 256.
** ============================================================ */
static unsigned
parse_size(const char *s)
{
    unsigned val;
    char     suffix;

    if (!s || !*s) return 0;

    val    = 0;
    suffix = '\0';

    while (*s >= '0' && *s <= '9') {
        val = val * 10U + (unsigned)(*s - '0');
        s++;
    }

    suffix = (char)toupper((unsigned char)*s);
    if (suffix == 'K') val *= 1024U;
    else if (suffix == 'M') val *= 1048576U;

    return val;
}

/* ============================================================
** strip_trailing
**
** Remove trailing whitespace in-place.
** ============================================================ */
static void
strip_trailing(char *s)
{
    int i;

    i = (int)strlen(s) - 1;
    while (i >= 0 && isspace((unsigned char)s[i]))
        s[i--] = '\0';
}

/* ============================================================
** blkbuf_bound
**
** The number of block buffers asked for, cut to UFSD_BC_MAXBUF.
** ============================================================ */
static unsigned
blkbuf_bound(unsigned n)
{
    if (n > UFSD_BC_MAXBUF) {
        wtof("UFSD162W PARMLIB: BLKBUF(%u) ABOVE %u, USING %u",
             n, UFSD_BC_MAXBUF, UFSD_BC_MAXBUF);
        return UFSD_BC_MAXBUF;
    }
    return n;
}

/* ============================================================
** cgbuf_bound
**
** The number of group buffers asked for, cut to UFSD_CG_MAXBUF.
** ============================================================ */
static unsigned
cgbuf_bound(unsigned n)
{
    if (n > UFSD_CG_MAXBUF) {
        wtof("UFSD164W PARMLIB: CGBUF(%u) ABOVE %u, USING %u",
             n, UFSD_CG_MAXBUF, UFSD_CG_MAXBUF);
        return UFSD_CG_MAXBUF;
    }
    return n;
}

/* ============================================================
** ufsd_cfg_free
**
** The MOUNT statements are kept on the heap, 188 bytes each, so that the
** configuration is not a stack local that grows with the mount limit.
** ============================================================ */
void
ufsd_cfg_free(UFSD_CONFIG *cfg)
{
    if (!cfg) return;
    free(cfg->mounts);
    cfg->mounts  = NULL;
    cfg->mcap    = 0;
    cfg->nmounts = 0;
}

/* ============================================================
** cfg_room
**
** Room for one more MOUNT statement: the table starts at 8 entries and
** doubles up to UFSD_CFG_MAX_MOUNTS, so a small parmlib costs little.
** Returns 1 when mounts[nmounts] can be written, 0 when there is no storage.
** ============================================================ */
static int
cfg_room(UFSD_CONFIG *cfg)
{
    UFSD_MOUNT_CFG *tab;
    unsigned        cap;

    if (cfg->nmounts < cfg->mcap) return 1;

    cap = cfg->mcap ? cfg->mcap * 2U : 8U;
    if (cap > (unsigned)UFSD_CFG_MAX_MOUNTS) cap = (unsigned)UFSD_CFG_MAX_MOUNTS;

    tab = (UFSD_MOUNT_CFG *)realloc(cfg->mounts, cap * sizeof *tab);
    if (!tab) return 0;
    cfg->mounts = tab;
    cfg->mcap   = cap;
    return 1;
}

/* ============================================================
** ufsd_cfg_read
**
** Read DD:UFSDPRM and parse into UFSD_CONFIG.
** Returns 0 on success, 8 on error.
** ============================================================ */
int
ufsd_cfg_read(UFSD_CONFIG *cfg)
{
    FILE *fp;
    char  line[512];
    int   in_comment;
    int   ioerr;
    int   nostor = 0;
    int   cfgerr = 0;      /* a statement that cannot be used: refuse to start */
    char  val[256];
    char *p;

    if (!cfg) return 8;

    memset(cfg, 0, sizeof(*cfg));
    cfg->root_blksize = 4096;

    fp = fopen("DD:UFSDPRM", "r");
    if (!fp) {
        wtof("UFSD100W CANNOT OPEN DD:UFSDPRM -- USING DEFAULTS");
        return 8;
    }

    in_comment = 0;

    while (fgets(line, (int)sizeof(line), fp)) {
        strip_trailing(line);

        /* Handle block comments */
        if (in_comment) {
            if (strstr(line, "*/"))
                in_comment = 0;
            continue;
        }

        /* Skip blank lines */
        p = line;
        while (isspace((unsigned char)*p)) p++;
        if (*p == '\0') continue;

        /* Full-line comment: '#' as the first non-blank character.
        ** Deliberately NOT honoured anywhere else on the line: the
        ** national characters @ # $ are legal in MVS dataset names and
        ** qualifiers, so DSN(SYS1.MY#LIB) -- and a PATH holding a '#' --
        ** must survive intact.  A trailing comment would truncate both. */
        if (*p == '#') continue;

        /* Start of block comment */
        if (p[0] == '/' && p[1] == '*') {
            if (!strstr(p + 2, "*/"))
                in_comment = 1;
            continue;
        }

        /* ROOT statement */
        if (strncmp(p, "ROOT", 4) == 0 && isspace((unsigned char)p[4])) {
            if (parse_param(p, "DSN", val, sizeof(val)))
                strncpy(cfg->root_dsname, val, 44);
            if (parse_param(p, "BLKSIZE", val, sizeof(val)))
                cfg->root_blksize = parse_size(val);
            if (cfg->root_blksize == 0)
                cfg->root_blksize = 4096;
            /* BLKBUF: the bound of the block buffer (ufsdbc.h); absent or
            ** 0 = UFSD_BC_DEFBUF, above UFSD_BC_MAXBUF is cut to it. */
            if (parse_param(p, "BLKBUF", val, sizeof(val)))
                cfg->blkbufs = blkbuf_bound(parse_size(val));
            /* CGBUF: the bound of the group cache (ufsdcg.h), the same way */
            if (parse_param(p, "CGBUF", val, sizeof(val)))
                cfg->cgbufs = cgbuf_bound(parse_size(val));
            continue;
        }

        /* SVC statement: the SVC number of the transport, 200 to 255
        ** (default UFSD_SVC_DEFAULT).  A site that uses 238 itself names
        ** another one; ufsd_svc_take() refuses a slot that is not free. */
        if (strncmp(p, "SVC", 3) == 0 && isspace((unsigned char)p[3])) {
            unsigned n;

            if (!parse_param(p, "NUMBER", val, sizeof(val))) {
                wtof("UFSD174E PARMLIB: SVC MISSING NUMBER()");
                cfgerr = 1;
                continue;
            }
            n = parse_size(val);
            if (n < 200U || n > 255U) {
                wtof("UFSD172E SVC %.8s IS NOT IN 200-255 -- NOT STARTING",
                     val);
                cfgerr = 1;
                continue;
            }
            cfg->svc = n;
            continue;
        }

        /* MOUNT statement */
        if (strncmp(p, "MOUNT", 5) == 0 && isspace((unsigned char)p[5])) {
            UFSD_MOUNT_CFG *m;

            if (cfg->nmounts >= UFSD_CFG_MAX_MOUNTS) {
                wtof("UFSD101W PARMLIB: TOO MANY MOUNT STATEMENTS "
                     "(MAX %u)", (unsigned)UFSD_CFG_MAX_MOUNTS);
                continue;
            }

            if (!cfg_room(cfg)) {
                wtof("UFSD107E PARMLIB: NO STORAGE FOR THE MOUNT STATEMENTS");
                nostor = 1;
                break;
            }

            m = &cfg->mounts[cfg->nmounts];
            memset(m, 0, sizeof(*m));
            m->mode = UFSD_MOUNT_RO;  /* default */

            if (!parse_param(p, "DSN", val, sizeof(val))) {
                wtof("UFSD102W PARMLIB: MOUNT MISSING DSN()");
                continue;
            }
            strncpy(m->dsname, val, 44);

            if (!parse_param(p, "PATH", val, sizeof(val))) {
                wtof("UFSD103W PARMLIB: MOUNT MISSING PATH()");
                continue;
            }
            strncpy(m->path, val, 127);

            if (parse_param(p, "MODE", val, sizeof(val))) {
                if (val[0] == 'R' && val[1] == 'W')
                    m->mode = UFSD_MOUNT_RW;
            }

            if (parse_param(p, "OWNER", val, sizeof(val)))
                strncpy(m->owner, val, 8);

            cfg->nmounts++;
            continue;
        }

        wtof("UFSD104W PARMLIB: UNRECOGNIZED STATEMENT: %.40s", p);
    }

    /* A read error is not end of file.  Since libc370 1.0.4 the DCBs
    ** the stdio layer opens carry a SYNAD, so an uncorrectable I/O
    ** error returns through fgets() as a NULL instead of ABEND S001 --
    ** and the loop above then ends exactly as it does at EOF.  Every
    ** statement past the failed block would be silently missing, which
    ** for a MOUNT list means a server that comes up looking healthy
    ** with filesystems absent.  A parmlib read in part is not a
    ** parmlib: stop.  */
    ioerr = ferror(fp);

    fclose(fp);

    if (nostor) {
        ufsd_cfg_free(cfg);
        return 8;
    }

    if (ioerr) {
        wtof("UFSD106E PARMLIB: READ ERROR -- CONFIGURATION INCOMPLETE");
        ufsd_cfg_free(cfg);
        return 8;
    }

    if (cfgerr) {
        ufsd_cfg_free(cfg);
        return 8;
    }

    if (cfg->root_dsname[0] == '\0') {
        wtof("UFSD105W PARMLIB: ROOT STATEMENT MISSING");
        ufsd_cfg_free(cfg);
        return 8;
    }

    return 0;
}
