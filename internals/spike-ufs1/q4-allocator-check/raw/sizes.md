
### ffsalloc.o

| function | scope | bytes | stack frame |
|---|---|---:|---:|
| `blkbits` | static | 184 | 88 |
| `runmask` | static | 212 | 88 |
| `ffs_fragacct` | public | 240 | 88 |
| `isblock` | static | 152 | 104 |
| `setblock` | static | 164 | 88 |
| `clrblock` | static | 180 | 88 |
| `count_blk` | static | 132 | 88 |
| `count_frag` | static | 136 | 88 |
| `count_cyl` | static | 216 | 88 |
| `ffs_mapsearch` | static | 584 | 120 |
| `ffs_alloccgblk` | static | 600 | 128 |
| `ffs_alloccg` | static | 960 | 128 |
| `ffs_fragextend` | static | 724 | 120 |
| `ffs_nodealloccg` | static | 624 | 120 |
| `ffs_hashalloc` | static | 384 | 112 |
| `ffs_alloc` | public | 540 | 128 |
| `ffs_blkfree` | public | 1112 | 120 |
| `ffs_realloccg` | public | 852 | 168 |
| `ffs_blkpref` | public | 952 | 136 |
| `ffs_dirpref` | public | 248 | 104 |
| `ffs_valloc` | public | 276 | 112 |
| `ffs_vfree` | public | 584 | 120 |
| **section total** | | **10056** | |

### ffsbal.o

| function | scope | bytes | stack frame |
|---|---|---:|---:|
| `blk_read` | static | 152 | 104 |
| `blk_write` | static | 152 | 104 |
| `blksize_of` | static | 176 | 88 |
| `grow_direct` | static | 432 | 136 |
| `ffs_balloc` | public | 2760 | 264 |
| `free_tree` | static | 480 | 144 |
| `ffs_free_all` | public | 348 | 112 |
| **section total** | | **4500** | |

### ffscg.o

| function | scope | bytes | stack frame |
|---|---|---:|---:|
| `ffs_mount` | public | 720 | 104 |
| `flush_slot` | static | 272 | 104 |
| `ffs_cgget` | public | 824 | 136 |
| `ffs_cgmod` | public | 176 | 88 |
| `ffs_sync` | public | 360 | 104 |
| `ffs_unmount` | public | 184 | 96 |
| `ffs_memsize` | public | 132 | 88 |
| **section total** | | **2668** | |

### ffsmkfs.o

| function | scope | bytes | stack frame |
|---|---|---:|---:|
| `ilog2` | static | 124 | 88 |
| `ispow2` | static | 108 | 88 |
| `cgbytes` | static | 136 | 88 |
| `mkfree_blk` | static | 396 | 88 |
| `initcg` | static | 1836 | 208 |
| `mk_maxfilesize` | static | 300 | 96 |
| `mk_fields` | static | 1312 | 176 |
| `mk_geometry` | static | 2540 | 344 |
| `mk_write` | static | 516 | 120 |
| `ffs_mkfs` | public | 476 | 96 |
| **section total** | | **7744** | |

### Grouped by task

| task | bytes |
|---|---:|
| Cylinder group choice | 1584 |
| Block and fragment allocation | 4260 |
| Free, bitmap and run helpers | 2728 |
| Inode allocation | 1484 |
| **allocation part (ffsalloc.o)** | **10056** |
| File block mapping and free (ffsbal.o) | 4500 |
| Mount, group cache, sync (ffscg.o) | 2668 |
| **allocator + mapping + cache** | **17224** |

### Deepest call chains (frames summed; calls through the I/O callbacks and into libc are not followed)

| entry | stack bytes | chain |
|---|---:|---|
| `ffs_alloc` | 704 | ffs_alloc > ffs_hashalloc > ffs_alloccg > ffs_alloccgblk > ffs_mapsearch > blkbits |
| `ffs_realloccg` | 744 | ffs_realloccg > ffs_hashalloc > ffs_alloccg > ffs_alloccgblk > ffs_mapsearch > blkbits |
| `ffs_blkfree` | 360 | ffs_blkfree > ffs_cgget > flush_slot |
| `ffs_valloc` | 584 | ffs_valloc > ffs_hashalloc > ffs_nodealloccg > ffs_cgget > flush_slot |
| `ffs_vfree` | 360 | ffs_vfree > ffs_cgget > flush_slot |
| `ffs_balloc` | 1144 | ffs_balloc > grow_direct > ffs_realloccg > ffs_hashalloc > ffs_alloccg > ffs_alloccgblk > ffs_mapsearch > blkbits |
| `ffs_free_all` | 616 | ffs_free_all > free_tree > ffs_blkfree > ffs_cgget > flush_slot |
| `ffs_mount` | 200 | ffs_mount > ffs_unmount > FREE |
| `ffs_sync` | 208 | ffs_sync > flush_slot |
| `ffs_mkfs` | 528 | ffs_mkfs > mk_geometry > cgbytes |
