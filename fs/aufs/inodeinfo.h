/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2005-2026 Junjiro R. Okajima
 */

/*
 * inode private data
 */

#ifndef __AUFS_INODEINFO_H__
#define __AUFS_INODEINFO_H__

#ifdef __KERNEL__

#include <linux/dcache.h>
#include <linux/fs.h>
#include <linux/list_bl.h>
#include "rwsem.h"

/* ig_flags */
#define AuIG_HALF_REFRESHED		1
#define au_ig_ftest(flags, name)	((flags) & AuIG_##name)
#define au_ig_fset(flags, name) \
	do { (flags) |= AuIG_##name; } while (0)
#define au_ig_fclr(flags, name) \
	do { (flags) &= ~AuIG_##name; } while (0)

struct au_iigen {
	spinlock_t	ig_spin;
	__u32		ig_generation, ig_flags;
};

struct au_vdir;
struct au_iinfo {
	struct au_iigen		ii_generation;
	struct super_block	*ii_hsb1;	/* no get/put */

	struct au_rwsem		ii_rwsem;
	aufs_bindex_t		ii_btop, ii_bbot;
	unsigned char		ii_tmpfile;	/* born with nlink == 0 */
	__u32			ii_higen;
	struct au_hinode	*ii_hinode;
	struct au_vdir		*ii_vdir;
};

struct au_icntnr {
	struct au_iinfo		iinfo;
	struct inode		vfs_inode;
	spinlock_t		nlink_spin; /* protects vfs_inode.i_nlink */
	struct hlist_bl_node	plink;
	struct rcu_head		rcu;
} ____cacheline_aligned_in_smp;

/* ---------------------------------------------------------------------- */

static inline struct au_iinfo *au_ii(struct inode *inode)
{
	BUG_ON(is_bad_inode(inode));
	return &(container_of(inode, struct au_icntnr, vfs_inode)->iinfo);
}

/*
 * the iinfo lock.  AuIiRwsemD() is the one of d_inode(@d), and
 * AuIiRwsemF() is the one of the file, which is the same as the one of the
 * dentry, since file_inode(file) is d_inode(file->f_path.dentry) for aufs.
 * The annotations for context analysis name the locks by them, and the
 * getters tell the analysis which lock they return by __returns_ctx_lock().
 */
#define AuIiRwsem(i)	(&au_ii(i)->ii_rwsem)

static inline struct rw_semaphore *au_ii_rwsem_d(struct dentry *d)
	__returns_ctx_lock(AuIiRwsem(d_inode(d)))
{
	return AuIiRwsem(d_inode(d));
}
#define AuIiRwsemD(d)	au_ii_rwsem_d(d)

static inline struct rw_semaphore *au_ii_rwsem_f(struct file *file)
	__returns_ctx_lock(AuIiRwsemD(file->f_path.dentry))
{
	return AuIiRwsem(file_inode(file));
}
#define AuIiRwsemF(f)	au_ii_rwsem_f(f)

#endif /* __KERNEL__ */
#endif /* __AUFS_INODEINFO_H__ */
