#ifndef Q2_DISK_H
#define Q2_DISK_H
struct disk_geom { unsigned dg_secsize; unsigned long long dg_secperunit; unsigned dg_secpercyl, dg_nsectors, dg_ntracks, dg_ncylinders; };
struct dkwedge_info { char dkw_parent[16]; char dkw_ptype[32]; char dkw_devname[16]; unsigned long long dkw_offset, dkw_size; };
#define DKW_PTYPE_FFS "ffs"
#define DKW_PTYPE_APPLEUFS "appleufs"
#endif
