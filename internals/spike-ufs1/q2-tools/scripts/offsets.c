#include <stddef.h>
#include <stdio.h>
#include <ufs/ufs/dinode.h>
#include <ufs/ufs/dir.h>
#include <ufs/ffs/fs.h>
#define F(f) printf("%-22s %4zu  size %zu\n", #f, offsetof(struct fs, f), sizeof(((struct fs*)0)->f))
#define D(f) printf("%-22s %4zu  size %zu\n", #f, offsetof(struct ufs1_dinode, f), sizeof(((struct ufs1_dinode*)0)->f))
int main(void) {
  printf("sizeof fs %zu dinode %zu\n", sizeof(struct fs), sizeof(struct ufs1_dinode));
  F(fs_sblkno);F(fs_cblkno);F(fs_iblkno);F(fs_dblkno);F(fs_old_time);F(fs_ncg);F(fs_bsize);F(fs_fsize);F(fs_frag);F(fs_minfree);F(fs_bmask);F(fs_fmask);F(fs_bshift);F(fs_fshift);F(fs_fragshift);F(fs_fsbtodb);F(fs_sbsize);F(fs_nindir);F(fs_inopb);F(fs_id);F(fs_cssize);F(fs_cgsize);F(fs_ipg);F(fs_fpg);F(fs_fmod);F(fs_clean);F(fs_ronly);F(fs_fsmnt);F(fs_maxbsize);F(fs_sblockloc);F(fs_time);F(fs_size);F(fs_dsize);F(fs_csaddr);F(fs_flags);F(fs_maxsymlinklen);F(fs_old_inodefmt);F(fs_maxfilesize);F(fs_state);F(fs_magic);
  D(di_mode);D(di_nlink);D(di_oldids);D(di_size);D(di_atime);D(di_mtime);D(di_ctime);D(di_db);D(di_ib);D(di_flags);D(di_blocks);D(di_gen);D(di_uid);D(di_gid);D(di_modrev);
  printf("NDADDR %d NIADDR %d\n", UFS_NDADDR, UFS_NIADDR);
  printf("direct d_ino %zu d_reclen %zu d_type %zu d_namlen %zu d_name %zu\n", offsetof(struct direct,d_ino), offsetof(struct direct,d_reclen), offsetof(struct direct,d_type), offsetof(struct direct,d_namlen), offsetof(struct direct,d_name));
  printf("SBLOCK %d SBLOCKSIZE %d\n", SBLOCK_UFS1, SBLOCKSIZE);
  return 0;
}
