// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2005-2026 Junjiro R. Okajima
 */

/*
 * dentry private data
 */

#include "aufs.h"

void au_di_init_once(void *_dinfo)
{
	struct au_dinfo *dinfo = _dinfo;

	au_rw_init(&dinfo->di_rwsem);
}

/* returns the new dinfo write-locked, see au_di_tmp_unlock() */
struct au_dinfo *au_di_alloc(struct super_block *sb, unsigned int lsc)
	__context_unsafe(/* the new dinfo is returned locked */)
{
	struct au_dinfo *dinfo;
	int nbr, i;

	dinfo = au_cache_alloc_dinfo();
	if (unlikely(!dinfo))
		goto out;

	nbr = au_sbbot(sb) + 1;
	if (nbr <= 0)
		nbr = 1;
	dinfo->di_hdentry = kzalloc_objs(*dinfo->di_hdentry, nbr, GFP_NOFS);
	if (dinfo->di_hdentry) {
		au_rw_write_lock_nested(&dinfo->di_rwsem, lsc);
		dinfo->di_btop = -1;
		dinfo->di_bbot = -1;
		dinfo->di_bwh = -1;
		dinfo->di_bdiropq = -1;
		dinfo->di_tmpfile = 0;
		for (i = 0; i < nbr; i++)
			dinfo->di_hdentry[i].hd_id = -1;
		dinfo->di_htmpfile = NULL;
		goto out;
	}

	au_cache_free_dinfo(dinfo);
	dinfo = NULL;

out:
	return dinfo;
}

void au_di_free(struct au_dinfo *dinfo)
{
	struct au_hdentry *p;
	aufs_bindex_t bbot, bindex;

	AuDebugOn(dinfo->di_htmpfile);

	/* dentry may not be revalidated */
	bindex = dinfo->di_btop;
	if (bindex >= 0) {
		bbot = dinfo->di_bbot;
		p = au_hdentry(dinfo, bindex);
		while (bindex++ <= bbot)
			au_hdput(p++);
	}
	au_kfree_try_rcu(dinfo->di_hdentry);
	au_cache_free_dinfo(dinfo);
}

void au_di_swap(struct au_dinfo *a, struct au_dinfo *b)
{
	struct au_hdentry *p;
	aufs_bindex_t bi;

	AuRwMustWriteLock(&a->di_rwsem);
	AuRwMustWriteLock(&b->di_rwsem);

#define DiSwap(v, name)				\
	do {					\
		v = a->di_##name;		\
		a->di_##name = b->di_##name;	\
		b->di_##name = v;		\
	} while (0)

	DiSwap(p, hdentry);
	DiSwap(bi, btop);
	DiSwap(bi, bbot);
	DiSwap(bi, bwh);
	DiSwap(bi, bdiropq);
	/* smp_mb(); */

#undef DiSwap
}

void au_di_cp(struct au_dinfo *dst, struct au_dinfo *src)
{
	AuRwMustWriteLock(&dst->di_rwsem);
	AuRwMustWriteLock(&src->di_rwsem);

	dst->di_btop = src->di_btop;
	dst->di_bbot = src->di_bbot;
	dst->di_bwh = src->di_bwh;
	dst->di_bdiropq = src->di_bdiropq;
	/* smp_mb(); */
}

int au_di_init(struct dentry *dentry)
	__context_unsafe(/* au_di_alloc() returns the dinfo write-locked */)
{
	int err;
	struct super_block *sb;
	struct au_dinfo *dinfo;

	err = 0;
	sb = dentry->d_sb;
	dinfo = au_di_alloc(sb, AuLsc_DI_CHILD);
	if (dinfo) {
		atomic_set(&dinfo->di_generation, au_sigen(sb));
		/* smp_mb(); */ /* atomic_set */
		dentry->d_fsdata = dinfo;
	} else
		err = -ENOMEM;

	return err;
}

void au_di_fin(struct dentry *dentry)
{
	struct au_dinfo *dinfo;

	dinfo = au_di(dentry);
	AuRwDestroy(&dinfo->di_rwsem);
	au_di_free(dinfo);
}

int au_di_realloc(struct au_dinfo *dinfo, int nbr, int may_shrink)
{
	int err, sz;
	struct au_hdentry *hdp;

	AuRwMustWriteLock(&dinfo->di_rwsem);

	err = -ENOMEM;
	sz = sizeof(*hdp) * (dinfo->di_bbot + 1);
	if (!sz)
		sz = sizeof(*hdp);
	hdp = au_kzrealloc(dinfo->di_hdentry, sz, sizeof(*hdp) * nbr, GFP_NOFS,
			   may_shrink);
	if (hdp) {
		dinfo->di_hdentry = hdp;
		err = 0;
	}

	return err;
}

/* ---------------------------------------------------------------------- */

static void ii_write_lock_lsc(struct inode *inode, unsigned int lsc)
	__acquires(AuIiRwsem(inode))
{
	switch (lsc) {
	case AuLsc_DI_CHILD:
		ii_write_lock_child(inode);
		break;
	case AuLsc_DI_CHILD2:
		ii_write_lock_child2(inode);
		break;
	case AuLsc_DI_CHILD3:
		ii_write_lock_child3(inode);
		break;
	case AuLsc_DI_PARENT:
		ii_write_lock_parent(inode);
		break;
	case AuLsc_DI_PARENT2:
		ii_write_lock_parent2(inode);
		break;
	case AuLsc_DI_PARENT3:
		ii_write_lock_parent3(inode);
		break;
	default:
		BUG();
	}
}

static void ii_read_lock_lsc(struct inode *inode, unsigned int lsc)
	__acquires_shared(AuIiRwsem(inode))
{
	switch (lsc) {
	case AuLsc_DI_CHILD:
		ii_read_lock_child(inode);
		break;
	case AuLsc_DI_CHILD2:
		ii_read_lock_child2(inode);
		break;
	case AuLsc_DI_CHILD3:
		ii_read_lock_child3(inode);
		break;
	case AuLsc_DI_PARENT:
		ii_read_lock_parent(inode);
		break;
	case AuLsc_DI_PARENT2:
		ii_read_lock_parent2(inode);
		break;
	case AuLsc_DI_PARENT3:
		ii_read_lock_parent3(inode);
		break;
	default:
		BUG();
	}
}

/*
 * do_di_ii_*() lock the iinfo too, and the dentry must be positive.
 * do_di_*() never touch the iinfo.
 */
void do_di_read_lock(struct dentry *d, unsigned int lsc)
{
	au_rw_read_lock_nested(AuDiRwsem(d), lsc);
}

void do_di_ii_read_lock(struct dentry *d, unsigned int lsc)
{
	AuDebugOn(!d_really_is_positive(d));
	au_rw_read_lock_nested(AuDiRwsem(d), lsc);
	ii_read_lock_lsc(d_inode(d), lsc);
}

void do_di_read_unlock(struct dentry *d)
{
	au_rw_read_unlock(AuDiRwsem(d));
}

void do_di_ii_read_unlock(struct dentry *d)
{
	au_dbg_verify_dinode(d);
	ii_read_unlock(d_inode(d));
	au_rw_read_unlock(AuDiRwsem(d));
}

void do_di_downgrade_lock(struct dentry *d)
{
	au_rw_dgrade_lock(AuDiRwsem(d));
}

/*
 * clang (23.1) warns "acquired exclusively and shared in the same scope" for
 * the second lock in the body of a function which releases and acquires
 * shared two locks.  The callers are still checked against its annotations.
 */
void do_di_ii_downgrade_lock(struct dentry *d)
	__context_unsafe(/* see above */)
{
	ii_downgrade_lock(d_inode(d));
	au_rw_dgrade_lock(AuDiRwsem(d));
}

void do_di_write_lock(struct dentry *d, unsigned int lsc)
{
	au_rw_write_lock_nested(AuDiRwsem(d), lsc);
}

void do_di_ii_write_lock(struct dentry *d, unsigned int lsc)
{
	AuDebugOn(!d_really_is_positive(d));
	au_rw_write_lock_nested(AuDiRwsem(d), lsc);
	ii_write_lock_lsc(d_inode(d), lsc);
}

void do_di_write_unlock(struct dentry *d)
{
	au_rw_write_unlock(AuDiRwsem(d));
}

void do_di_ii_write_unlock(struct dentry *d)
{
	au_dbg_verify_dinode(d);
	ii_write_unlock(d_inode(d));
	au_rw_write_unlock(AuDiRwsem(d));
}

/*
 * transitional: AuLock_IPOS, the iinfo is locked only when the dentry is
 * positive.  It is not described for context analysis.
 */
static void ii_write_lock_lsc_ipos(struct inode *inode, unsigned int lsc)
	__context_unsafe(/* AuLock_IPOS: not annotated */)
{
	ii_write_lock_lsc(inode, lsc);
}

static void ii_read_lock_lsc_ipos(struct inode *inode, unsigned int lsc)
	__context_unsafe(/* AuLock_IPOS: not annotated */)
{
	ii_read_lock_lsc(inode, lsc);
}

void di_read_lock_do_ipos(struct dentry *d, int flags, unsigned int lsc)
{
	struct inode *inode;

	au_rw_read_lock_nested(AuDiRwsem(d), lsc);
	if (d_really_is_positive(d)) {
		inode = d_inode(d);
		if (au_ftest_lock(flags, IW))
			ii_write_lock_lsc_ipos(inode, lsc);
		else if (au_ftest_lock(flags, IR))
			ii_read_lock_lsc_ipos(inode, lsc);
	}
}

void di_read_unlock_do_ipos(struct dentry *d, int flags)
{
	struct inode *inode;

	if (d_really_is_positive(d)) {
		inode = d_inode(d);
		/* ii_rwsem is not annotated */
		if (au_ftest_lock(flags, IW)) {
			au_dbg_verify_dinode(d);
			context_unsafe(ii_write_unlock(inode));
		} else if (au_ftest_lock(flags, IR)) {
			au_dbg_verify_dinode(d);
			context_unsafe(ii_read_unlock(inode));
		}
	}
	au_rw_read_unlock(AuDiRwsem(d));
}

static void ii_downgrade_lock_ipos(struct inode *inode)
	__context_unsafe(/* AuLock_IPOS: not annotated */)
{
	ii_downgrade_lock(inode);
}

void di_downgrade_lock_do_ipos(struct dentry *d, int flags)
{
	if (d_really_is_positive(d) && au_ftest_lock(flags, IR))
		ii_downgrade_lock_ipos(d_inode(d));
	au_rw_dgrade_lock(AuDiRwsem(d));
}

void di_write_lock_do_ipos(struct dentry *d, unsigned int lsc)
{
	au_rw_write_lock_nested(AuDiRwsem(d), lsc);
	if (d_really_is_positive(d))
		ii_write_lock_lsc_ipos(d_inode(d), lsc);
}

void di_write_unlock_do_ipos(struct dentry *d)
{
	au_dbg_verify_dinode(d);
	/* ii_rwsem is not annotated */
	if (d_really_is_positive(d))
		context_unsafe(ii_write_unlock(d_inode(d)));
	au_rw_write_unlock(AuDiRwsem(d));
}

/*
 * the dst dentry of rename(2) may be negative, and its iinfo is locked only
 * when positive, which is not described for context analysis.  The dst
 * stays positive/negative since the VFS locks both parent dirs.
 */
static void di_write_lock_ren_dst(struct dentry *dst, unsigned int lsc)
	__acquires(AuDiRwsem(dst))
{
	do_di_write_lock(dst, lsc);
	if (d_really_is_positive(dst))
		ii_write_lock_lsc_ipos(d_inode(dst), lsc);
}

static void ii_write_unlock_ren_dst(struct dentry *dst)
	__context_unsafe(/* the iinfo is locked when positive */)
{
	if (d_really_is_positive(dst)) {
		au_dbg_verify_dinode(dst);
		ii_write_unlock(d_inode(dst));
	}
}

void di_write_lock2_child_rename(struct dentry *dst, struct dentry *src,
				 int isdir)
{
	AuDebugOn(dst == src
		  || d_inode(dst) == d_inode(src)
		  || dst->d_sb != src->d_sb);

	if ((isdir && au_test_subdir(dst, src))
	    || dst < src) {
		di_write_lock_ren_dst(dst, AuLsc_DI_CHILD);
		di_write_lock_child2(src, AuLock_IW);
	} else {
		di_write_lock_child(src, AuLock_IW);
		di_write_lock_ren_dst(dst, AuLsc_DI_CHILD2);
	}
}

void di_write_unlock2_child_rename(struct dentry *dst, struct dentry *src)
{
	ii_write_unlock_ren_dst(dst);
	di_write_unlock(dst, /*flags*/0);
	di_write_unlock(src, AuLock_IW);
}

void di_write_lock2_child_link(struct dentry *dentry, struct dentry *src_dentry)
{
	AuDebugOn(dentry == src_dentry
		  || d_really_is_positive(dentry)
		  || dentry->d_sb != src_dentry->d_sb);

	if (dentry < src_dentry) {
		di_write_lock_child(dentry, /*flags*/0);
		di_write_lock_child2(src_dentry, AuLock_IW);
	} else {
		di_write_lock_child(src_dentry, AuLock_IW);
		di_write_lock_child2(dentry, /*flags*/0);
	}
}

void di_write_unlock2_child_link(struct dentry *dentry,
				 struct dentry *src_dentry)
{
	di_write_unlock(dentry, /*flags*/0);
	di_write_unlock(src_dentry, AuLock_IW);
}

void di_write_lock2_parent(struct dentry *d1, struct dentry *d2, int isdir)
{
	AuDebugOn(d1 == d2
		  || d_inode(d1) == d_inode(d2)
		  || d1->d_sb != d2->d_sb);

	if ((isdir && au_test_subdir(d1, d2))
	    || d1 < d2) {
		di_write_lock_parent(d1, AuLock_IW);
		di_write_lock_parent2(d2, AuLock_IW);
	} else {
		di_write_lock_parent(d2, AuLock_IW);
		di_write_lock_parent2(d1, AuLock_IW);
	}
}

void di_write_unlock2_parent(struct dentry *d1, struct dentry *d2)
{
	di_write_unlock(d1, AuLock_IW);
	di_write_unlock(d2, AuLock_IW);
}

/* ---------------------------------------------------------------------- */

struct dentry *au_h_dptr(struct dentry *dentry, aufs_bindex_t bindex)
{
	struct dentry *d;

	DiMustAnyLock(dentry);

	if (au_dbtop(dentry) < 0 || bindex < au_dbtop(dentry))
		return NULL;
	AuDebugOn(bindex < 0);
	d = au_hdentry(au_di(dentry), bindex)->hd_dentry;
	AuDebugOn(d && au_dcount(d) <= 0);
	return d;
}

/*
 * extended version of au_h_dptr().
 * returns a hashed and positive (or linkable) h_dentry in bindex, NULL, or
 * error.
 */
struct dentry *au_h_d_alias(struct dentry *dentry, aufs_bindex_t bindex)
{
	struct dentry *h_dentry;
	struct inode *inode, *h_inode;

	AuDebugOn(d_really_is_negative(dentry));

	h_dentry = NULL;
	if (au_dbtop(dentry) <= bindex
	    && bindex <= au_dbbot(dentry))
		h_dentry = au_h_dptr(dentry, bindex);
	if (h_dentry && !au_d_linkable(h_dentry)) {
		dget(h_dentry);
		goto out; /* success */
	}

	inode = d_inode(dentry);
	AuDebugOn(bindex < au_ibtop(inode));
	AuDebugOn(au_ibbot(inode) < bindex);
	h_inode = au_h_iptr(inode, bindex);
	h_dentry = d_find_alias(h_inode);
	if (h_dentry) {
		if (!IS_ERR(h_dentry)) {
			if (!au_d_linkable(h_dentry))
				goto out; /* success */
			dput(h_dentry);
		} else
			goto out;
	}

	if (au_opt_test(au_mntflags(dentry->d_sb), PLINK)) {
		h_dentry = au_plink_lkup(inode, bindex);
		AuDebugOn(!h_dentry);
		if (!IS_ERR(h_dentry)) {
			if (!au_d_hashed_positive(h_dentry))
				goto out; /* success */
			dput(h_dentry);
			h_dentry = NULL;
		}
	}

out:
	AuDbgDentry(h_dentry);
	return h_dentry;
}

aufs_bindex_t au_dbtail(struct dentry *dentry)
{
	aufs_bindex_t bbot, bwh;

	bbot = au_dbbot(dentry);
	if (0 <= bbot) {
		bwh = au_dbwh(dentry);
		if (!bwh)
			return bwh;
		if (0 < bwh && bwh < bbot)
			return bwh - 1;
	}
	return bbot;
}

aufs_bindex_t au_dbtaildir(struct dentry *dentry)
{
	aufs_bindex_t bbot, bopq;

	bbot = au_dbtail(dentry);
	if (0 <= bbot) {
		bopq = au_dbdiropq(dentry);
		if (0 <= bopq && bopq < bbot)
			bbot = bopq;
	}
	return bbot;
}

/* ---------------------------------------------------------------------- */

void au_set_h_dptr(struct dentry *dentry, aufs_bindex_t bindex,
		   struct dentry *h_dentry)
{
	struct au_dinfo *dinfo;
	struct au_hdentry *hd;
	struct au_branch *br;

	DiMustWriteLock(dentry);

	dinfo = au_di(dentry);
	hd = au_hdentry(dinfo, bindex);
	au_hdput(hd);
	hd->hd_dentry = h_dentry;
	if (h_dentry) {
		br = au_sbr(dentry->d_sb, bindex);
		hd->hd_id = br->br_id;
	}
}

int au_dbrange_test(struct dentry *dentry)
{
	int err;
	aufs_bindex_t btop, bbot;

	err = 0;
	btop = au_dbtop(dentry);
	bbot = au_dbbot(dentry);
	if (btop >= 0)
		AuDebugOn(bbot < 0 && btop > bbot);
	else {
		err = -EIO;
		AuDebugOn(bbot >= 0);
	}

	return err;
}

int au_digen_test(struct dentry *dentry, unsigned int sigen)
{
	int err;

	err = 0;
	if (unlikely(au_digen(dentry) != sigen
		     || au_iigen_test(d_inode(dentry), sigen)))
		err = -EIO;

	return err;
}

void au_update_digen(struct dentry *dentry)
{
	atomic_set(&au_di(dentry)->di_generation, au_sigen(dentry->d_sb));
	/* smp_mb(); */ /* atomic_set */
}

void au_update_dbrange(struct dentry *dentry, int do_put_zero)
{
	struct au_dinfo *dinfo;
	struct dentry *h_d;
	struct au_hdentry *hdp;
	aufs_bindex_t bindex, bbot;

	DiMustWriteLock(dentry);

	dinfo = au_di(dentry);
	if (!dinfo || dinfo->di_btop < 0)
		return;

	if (do_put_zero) {
		bbot = dinfo->di_bbot;
		bindex = dinfo->di_btop;
		hdp = au_hdentry(dinfo, bindex);
		for (; bindex <= bbot; bindex++, hdp++) {
			h_d = hdp->hd_dentry;
			if (h_d && d_is_negative(h_d))
				au_set_h_dptr(dentry, bindex, NULL);
		}
	}

	dinfo->di_btop = 0;
	hdp = au_hdentry(dinfo, dinfo->di_btop);
	for (; dinfo->di_btop <= dinfo->di_bbot; dinfo->di_btop++, hdp++)
		if (hdp->hd_dentry)
			break;
	if (dinfo->di_btop > dinfo->di_bbot) {
		dinfo->di_btop = -1;
		dinfo->di_bbot = -1;
		return;
	}

	hdp = au_hdentry(dinfo, dinfo->di_bbot);
	for (; dinfo->di_bbot >= 0; dinfo->di_bbot--, hdp--)
		if (hdp->hd_dentry)
			break;
	AuDebugOn(dinfo->di_btop > dinfo->di_bbot || dinfo->di_bbot < 0);
}

void au_update_dbtop(struct dentry *dentry)
{
	aufs_bindex_t bindex, bbot;
	struct dentry *h_dentry;

	bbot = au_dbbot(dentry);
	for (bindex = au_dbtop(dentry); bindex <= bbot; bindex++) {
		h_dentry = au_h_dptr(dentry, bindex);
		if (!h_dentry)
			continue;
		if (d_is_positive(h_dentry)) {
			au_set_dbtop(dentry, bindex);
			return;
		}
		au_set_h_dptr(dentry, bindex, NULL);
	}
}

void au_update_dbbot(struct dentry *dentry)
{
	aufs_bindex_t bindex, btop;
	struct dentry *h_dentry;

	btop = au_dbtop(dentry);
	for (bindex = au_dbbot(dentry); bindex >= btop; bindex--) {
		h_dentry = au_h_dptr(dentry, bindex);
		if (!h_dentry)
			continue;
		if (d_is_positive(h_dentry)) {
			au_set_dbbot(dentry, bindex);
			return;
		}
		au_set_h_dptr(dentry, bindex, NULL);
	}
}

int au_find_dbindex(struct dentry *dentry, struct dentry *h_dentry)
{
	aufs_bindex_t bindex, bbot;

	bbot = au_dbbot(dentry);
	for (bindex = au_dbtop(dentry); bindex <= bbot; bindex++)
		if (au_h_dptr(dentry, bindex) == h_dentry)
			return bindex;
	return -1;
}
