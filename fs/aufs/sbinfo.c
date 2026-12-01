// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2005-2026 Junjiro R. Okajima
 */

/*
 * superblock private data
 */

#include <linux/iversion.h>
#include "aufs.h"

/*
 * they are necessary regardless sysfs is disabled.
 */
void au_si_free(struct kobject *kobj)
{
	int i;
	struct au_sbinfo *sbinfo;

	sbinfo = container_of(kobj, struct au_sbinfo, si_kobj);
	for (i = 0; i < AuPlink_NHASH; i++)
		AuDebugOn(!hlist_bl_empty(sbinfo->si_plink + i));
	AuDebugOn(atomic_read(&sbinfo->si_nowait.nw_len));

	AuLCntZero(au_lcnt_read(&sbinfo->si_ninodes, /*do_rev*/0));
	au_lcnt_fin(&sbinfo->si_ninodes, /*do_sync*/0);
	AuLCntZero(au_lcnt_read(&sbinfo->si_nfiles, /*do_rev*/0));
	au_lcnt_fin(&sbinfo->si_nfiles, /*do_sync*/0);

	dbgaufs_si_fin(sbinfo);
	au_rw_write_lock(&sbinfo->si_rwsem);
	au_br_free(sbinfo);
	au_rw_write_unlock(&sbinfo->si_rwsem);

	au_kfree_try_rcu(sbinfo->si_branch);
	mutex_destroy(&sbinfo->si_xib_mtx);
	AuRwDestroy(&sbinfo->si_rwsem);

	au_lcnt_wait_for_fin(&sbinfo->si_ninodes);
	/* si_nfiles is waited too */
	au_kfree_rcu(sbinfo);
}

/* returns the new sbinfo write-locked */
struct au_sbinfo *au_si_alloc(struct super_block *sb)
	__context_unsafe(/* the new sbinfo is returned locked */)
{
	struct au_sbinfo *sbinfo;
	int err, i;

	err = -ENOMEM;
	sbinfo = kzalloc_obj(*sbinfo, GFP_NOFS);
	if (unlikely(!sbinfo))
		goto out;

	/* will be reallocated separately */
	sbinfo->si_branch = kzalloc_obj(*sbinfo->si_branch, GFP_NOFS);
	if (unlikely(!sbinfo->si_branch))
		goto out_sbinfo;

	err = sysaufs_si_init(sbinfo);
	if (!err) {
		dbgaufs_si_null(sbinfo);
		err = dbgaufs_si_init(sbinfo);
		if (unlikely(err))
			kobject_put(&sbinfo->si_kobj);
	}
	if (unlikely(err))
		goto out_br;

	au_nwt_init(&sbinfo->si_nowait);
	au_rw_init_wlock(&sbinfo->si_rwsem);

	au_lcnt_init(&sbinfo->si_ninodes, /*release*/NULL);
	au_lcnt_init(&sbinfo->si_nfiles, /*release*/NULL);

	sbinfo->si_bbot = -1;
	sbinfo->si_last_br_id = AUFS_BRANCH_MAX / 2;

	sbinfo->si_wbr_copyup = AuWbrCopyup_Def;
	sbinfo->si_wbr_create = AuWbrCreate_Def;
	sbinfo->si_wbr_copyup_ops = au_wbr_copyup_ops + sbinfo->si_wbr_copyup;
	sbinfo->si_wbr_create_ops = au_wbr_create_ops + sbinfo->si_wbr_create;

	au_fhsm_init(sbinfo);

	sbinfo->si_mntflags = au_opts_plink(AuOpt_Def);

	sbinfo->si_xino_jiffy = jiffies;
	sbinfo->si_xino_expire
		= msecs_to_jiffies(AUFS_XINO_DEF_SEC * MSEC_PER_SEC);
	mutex_init(&sbinfo->si_xib_mtx);
	/* leave si_xib_last_pindex and si_xib_next_bit */

	INIT_HLIST_BL_HEAD(&sbinfo->si_aopen);

	sbinfo->si_rdcache = msecs_to_jiffies(AUFS_RDCACHE_DEF * MSEC_PER_SEC);
	sbinfo->si_rdblk = AUFS_RDBLK_DEF;
	sbinfo->si_rdhash = AUFS_RDHASH_DEF;
	sbinfo->si_dirwh = AUFS_DIRWH_DEF;

	for (i = 0; i < AuPlink_NHASH; i++)
		INIT_HLIST_BL_HEAD(sbinfo->si_plink + i);
	init_waitqueue_head(&sbinfo->si_plink_wq);
	spin_lock_init(&sbinfo->si_plink_maint_lock);

	INIT_HLIST_BL_HEAD(&sbinfo->si_files);

	/* with getattr by default */
	sbinfo->si_iop_array = aufs_iop;

	/* leave other members for sysaufs and si_mnt. */
	sbinfo->si_sb = sb;
	if (sb) {
		sb->s_fs_info = sbinfo;
		si_pid_set(sb);
	}
	return sbinfo; /* success */

out_br:
	au_kfree_try_rcu(sbinfo->si_branch);
out_sbinfo:
	au_kfree_rcu(sbinfo);
out:
	return ERR_PTR(err);
}

int au_sbr_realloc(struct au_sbinfo *sbinfo, int nbr, int may_shrink)
{
	int err, sz;
	struct au_branch **brp;

	AuRwMustWriteLock(&sbinfo->si_rwsem);

	err = -ENOMEM;
	sz = sizeof(*brp) * (sbinfo->si_bbot + 1);
	if (unlikely(!sz))
		sz = sizeof(*brp);
	brp = au_kzrealloc(sbinfo->si_branch, sz, sizeof(*brp) * nbr, GFP_NOFS,
			   may_shrink);
	if (brp) {
		sbinfo->si_branch = brp;
		err = 0;
	}

	return err;
}

/* ---------------------------------------------------------------------- */

unsigned int au_sigen_inc(struct super_block *sb)
{
	unsigned int gen;
	struct inode *inode;

	SiMustWriteLock(sb);

	gen = ++au_sbi(sb)->si_generation;
	au_update_digen(sb->s_root);
	inode = d_inode(sb->s_root);
	au_update_iigen(inode, /*half*/0);
	inode_inc_iversion(inode);
	return gen;
}

aufs_bindex_t au_new_br_id(struct super_block *sb)
{
	aufs_bindex_t br_id;
	int i;
	struct au_sbinfo *sbinfo;

	SiMustWriteLock(sb);

	sbinfo = au_sbi(sb);
	for (i = 0; i <= AUFS_BRANCH_MAX; i++) {
		br_id = ++sbinfo->si_last_br_id;
		AuDebugOn(br_id < 0);
		if (br_id && au_br_index(sb, br_id) < 0)
			return br_id;
	}

	return -1;
}

/* ---------------------------------------------------------------------- */

/* it is ok that new 'nwt' tasks are appended while we are sleeping */
static void si_flush(struct super_block *sb, int flags)
{
	if (au_ftest_lock(flags, FLUSH))
		au_nwt_flush(&au_sbi(sb)->si_nowait);
}

/* wait for the pseudo-link maintainer to leave, si_rwsem not held */
static void si_plink_maint_wait(struct super_block *sb, int flags)
{
	struct au_sbinfo *sbi = au_sbi(sb);

	/* if there is no i_mutex lock in VFS, we don't need to wait */
	/* AuDebugOn(!lockdep_depth(current)); */

	/* gave up wake_up_bit() */
	wait_event(sbi->si_plink_wq, !sbi->si_plink_maint_pid);
	si_flush(sb, flags);
}

/*
 * Never fails.  With AuLock_NOPLMW, sleeps (with si_rwsem released) while
 * another process maintains the pseudo-links.  The si_read_lock() macro
 * calls do_si_read_lock_noplm() instead for AuLock_NOPLM.
 */
void do_si_read_lock(struct super_block *sb, int flags)
{
	AuDebugOn(au_ftest_lock(flags, NOPLM));

	si_flush(sb, flags);
	si_noflush_read_lock(sb);
	if (!au_ftest_lock(flags, NOPLMW))
		return;
	while (au_plink_maint(sb, flags)) {
		si_read_unlock(sb);
		si_plink_maint_wait(sb, flags);
		si_noflush_read_lock(sb);
	}
}

void do_si_write_lock(struct super_block *sb, int flags)
{
	AuDebugOn(au_ftest_lock(flags, NOPLM));

	si_flush(sb, flags);
	/* au_debug_on(); AuDbgSleep(5); au_debug_off(); */
	si_noflush_write_lock(sb);
	/* pr_info("here\n"); */
	if (!au_ftest_lock(flags, NOPLMW))
		return;
	while (au_plink_maint(sb, flags)) {
		si_write_unlock(sb);
		si_plink_maint_wait(sb, flags);
		si_noflush_write_lock(sb);
	}
}

/*
 * @flags must contain AuLock_NOPLM.  Returns -EAGAIN, with si_rwsem NOT
 * held, if another process maintains the pseudo-links; 0 with it held.
 */
int do_si_read_lock_noplm(struct super_block *sb, int flags)
{
	int err;

	AuDebugOn(!au_ftest_lock(flags, NOPLM));

	si_flush(sb, flags);
	si_noflush_read_lock(sb);
	err = au_plink_maint(sb, flags);
	if (unlikely(err))
		si_read_unlock(sb);

	return err;
}

int do_si_write_lock_noplm(struct super_block *sb, int flags)
{
	int err;

	AuDebugOn(!au_ftest_lock(flags, NOPLM));

	si_flush(sb, flags);
	si_noflush_write_lock(sb);
	err = au_plink_maint(sb, flags);
	if (unlikely(err))
		si_write_unlock(sb);

	return err;
}

/*
 * dentry and super_block lock. call at entry point.
 *
 * Called through the aufs_read_{lock,unlock}() macros in super.h, which
 * select one of these by @flags.  do_aufs_read_lock{,_gen_noplm}{,_ii}()
 * read-lock the dinfo and the _dw variants write-lock it.  The _ii variants
 * lock the iinfo too (read with AuLock_IR, write with AuLock_DW and
 * AuLock_IW), and the dentry must be positive.  The _gen_noplm variants are
 * for AuLock_GEN and/or AuLock_NOPLM and may fail, the others never fail.
 */

/*
 * transitional: the variants without _ii take AuLock_IPOS, the iinfo is
 * locked only for a positive dentry then, see dinfo.c.
 */
static void aufs_di_read_lock(struct dentry *dentry, int flags)
	__acquires_shared(AuDiRwsem(dentry))
{
	if (au_ftest_lock(flags, IPOS))
		di_read_lock_do_ipos(dentry, flags, AuLsc_DI_CHILD);
	else
		do_di_read_lock(dentry, AuLsc_DI_CHILD);
}

static void aufs_di_write_lock(struct dentry *dentry, int flags)
	__acquires(AuDiRwsem(dentry))
{
	if (au_ftest_lock(flags, IPOS))
		di_write_lock_do_ipos(dentry, AuLsc_DI_CHILD);
	else
		do_di_write_lock(dentry, AuLsc_DI_CHILD);
}

static void aufs_di_read_unlock(struct dentry *dentry, int flags)
	__releases_shared(AuDiRwsem(dentry))
{
	if (au_ftest_lock(flags, IPOS))
		di_read_unlock_do_ipos(dentry, flags);
	else
		do_di_read_unlock(dentry);
}

static void aufs_di_write_unlock(struct dentry *dentry, int flags)
	__releases(AuDiRwsem(dentry))
{
	if (au_ftest_lock(flags, IPOS))
		di_write_unlock_do_ipos(dentry);
	else
		do_di_write_unlock(dentry);
}

void do_aufs_read_lock(struct dentry *dentry, int flags)
{
	AuDebugOn(au_ftest_lock(flags, GEN) || au_ftest_lock(flags, NOPLM));
	AuDebugOn(au_ftest_lock(flags, DW));

	do_si_read_lock(dentry->d_sb, flags);
	aufs_di_read_lock(dentry, flags);
}

void do_aufs_read_lock_ii(struct dentry *dentry, int flags)
{
	AuDebugOn(au_ftest_lock(flags, GEN) || au_ftest_lock(flags, NOPLM));
	AuDebugOn(au_ftest_lock(flags, DW));

	do_si_read_lock(dentry->d_sb, flags);
	do_di_ii_read_lock(dentry, AuLsc_DI_CHILD);
}

void do_aufs_read_lock_dw(struct dentry *dentry, int flags)
{
	AuDebugOn(au_ftest_lock(flags, GEN) || au_ftest_lock(flags, NOPLM));
	AuDebugOn(!au_ftest_lock(flags, DW));

	do_si_read_lock(dentry->d_sb, flags);
	aufs_di_write_lock(dentry, flags);
}

void do_aufs_read_lock_dw_ii(struct dentry *dentry, int flags)
{
	AuDebugOn(au_ftest_lock(flags, GEN) || au_ftest_lock(flags, NOPLM));
	AuDebugOn(!au_ftest_lock(flags, DW));

	do_si_read_lock(dentry->d_sb, flags);
	do_di_ii_write_lock(dentry, AuLsc_DI_CHILD);
}

/* si_rwsem part of do_aufs_read_lock_gen_noplm*() */
static int aufs_si_read_lock_noplm(struct super_block *sb, int flags)
	__cond_acquires_shared(0, &au_sbi(sb)->si_rwsem)
{
	if (au_ftest_lock(flags, NOPLM))
		return do_si_read_lock_noplm(sb, flags);
	do_si_read_lock(sb, flags);
	return 0;
}

/* AuLock_GEN part of do_aufs_read_lock_gen_noplm*(), with locks held */
static int aufs_read_lock_test_gen(struct dentry *dentry, int flags)
{
	int err;
	struct super_block *sb;

	err = 0;
	if (au_ftest_lock(flags, GEN)) {
		sb = dentry->d_sb;
		err = au_digen_test(dentry, au_sigen(sb));
		if (!au_opt_test(au_mntflags(sb), UDBA_NONE))
			AuDebugOn(!err && au_dbrange_test(dentry));
		else if (!err)
			err = au_dbrange_test(dentry);
	}

	return err;
}

/*
 * Returns 0 with the locks held, or an error (generation mismatch, -EAGAIN
 * for AuLock_NOPLM) with nothing held.
 */
int do_aufs_read_lock_gen_noplm(struct dentry *dentry, int flags)
{
	int err;

	AuDebugOn(!au_ftest_lock(flags, GEN) && !au_ftest_lock(flags, NOPLM));
	AuDebugOn(au_ftest_lock(flags, DW));

	err = aufs_si_read_lock_noplm(dentry->d_sb, flags);
	if (unlikely(err))
		goto out;

	aufs_di_read_lock(dentry, flags);
	err = aufs_read_lock_test_gen(dentry, flags);
	if (unlikely(err))
		do_aufs_read_unlock(dentry, flags);

out:
	return err;
}

int do_aufs_read_lock_gen_noplm_ii(struct dentry *dentry, int flags)
{
	int err;

	AuDebugOn(!au_ftest_lock(flags, GEN) && !au_ftest_lock(flags, NOPLM));
	AuDebugOn(au_ftest_lock(flags, DW));

	err = aufs_si_read_lock_noplm(dentry->d_sb, flags);
	if (unlikely(err))
		goto out;

	do_di_ii_read_lock(dentry, AuLsc_DI_CHILD);
	err = aufs_read_lock_test_gen(dentry, flags);
	if (unlikely(err))
		do_aufs_read_unlock_ii(dentry, flags);

out:
	return err;
}

int do_aufs_read_lock_gen_noplm_dw(struct dentry *dentry, int flags)
{
	int err;

	AuDebugOn(!au_ftest_lock(flags, GEN) && !au_ftest_lock(flags, NOPLM));
	AuDebugOn(!au_ftest_lock(flags, DW));

	err = aufs_si_read_lock_noplm(dentry->d_sb, flags);
	if (unlikely(err))
		goto out;

	aufs_di_write_lock(dentry, flags);
	err = aufs_read_lock_test_gen(dentry, flags);
	if (unlikely(err))
		do_aufs_read_unlock_dw(dentry, flags);

out:
	return err;
}

int do_aufs_read_lock_gen_noplm_dw_ii(struct dentry *dentry, int flags)
{
	int err;

	AuDebugOn(!au_ftest_lock(flags, GEN) && !au_ftest_lock(flags, NOPLM));
	AuDebugOn(!au_ftest_lock(flags, DW));

	err = aufs_si_read_lock_noplm(dentry->d_sb, flags);
	if (unlikely(err))
		goto out;

	do_di_ii_write_lock(dentry, AuLsc_DI_CHILD);
	err = aufs_read_lock_test_gen(dentry, flags);
	if (unlikely(err))
		do_aufs_read_unlock_dw_ii(dentry, flags);

out:
	return err;
}

void do_aufs_read_unlock(struct dentry *dentry, int flags)
{
	AuDebugOn(au_ftest_lock(flags, DW));

	aufs_di_read_unlock(dentry, flags);
	si_read_unlock(dentry->d_sb);
}

void do_aufs_read_unlock_ii(struct dentry *dentry, int flags)
{
	AuDebugOn(au_ftest_lock(flags, DW));

	do_di_ii_read_unlock(dentry);
	si_read_unlock(dentry->d_sb);
}

void do_aufs_read_unlock_dw(struct dentry *dentry, int flags)
{
	AuDebugOn(!au_ftest_lock(flags, DW));

	aufs_di_write_unlock(dentry, flags);
	si_read_unlock(dentry->d_sb);
}

void do_aufs_read_unlock_dw_ii(struct dentry *dentry, int flags)
{
	AuDebugOn(!au_ftest_lock(flags, DW));

	do_di_ii_write_unlock(dentry);
	si_read_unlock(dentry->d_sb);
}

void aufs_write_lock(struct dentry *dentry)
{
	do_si_write_lock(dentry->d_sb, AuLock_FLUSH | AuLock_NOPLMW);
	di_write_lock_child(dentry, AuLock_IW);
}

void aufs_write_unlock(struct dentry *dentry)
{
	di_write_unlock(dentry, AuLock_IW);
	si_write_unlock(dentry->d_sb);
}

/* AuLock_GEN part of aufs_read_and_write_lock2_*(), with locks held */
static int aufs_lock2_test_gen(struct dentry *d1, struct dentry *d2, int flags)
{
	int err;
	unsigned int sigen;

	err = 0;
	if (au_ftest_lock(flags, GEN)) {
		sigen = au_sigen(d1->d_sb);
		err = au_digen_test(d1, sigen);
		AuDebugOn(!err && au_dbrange_test(d1));
		if (!err) {
			err = au_digen_test(d2, sigen);
			AuDebugOn(!err && au_dbrange_test(d2));
		}
	}

	return err;
}

/*
 * for rename(2), the dst dentry whose iinfo is locked only when positive (not
 * described for context analysis), and the positive src dentry.
 */
int aufs_read_and_write_lock2_rename(struct dentry *dst, struct dentry *src,
				     int flags)
{
	int err;

	err = aufs_si_read_lock_noplm(dst->d_sb, flags);
	if (unlikely(err))
		goto out;

	di_write_lock2_child_rename(dst, src, au_ftest_lock(flags, DIRS));
	err = aufs_lock2_test_gen(dst, src, flags);
	if (unlikely(err))
		aufs_read_and_write_unlock2_rename(dst, src);

out:
	return err;
}

void aufs_read_and_write_unlock2_rename(struct dentry *dst,
					struct dentry *src)
{
	di_write_unlock2_child_rename(dst, src);
	si_read_unlock(dst->d_sb);
}

/*
 * for link(2), the new negative @dentry and the positive @src_dentry, whose
 * iinfo is locked too.  The iinfo is shared by them once linked, and
 * released through @src_dentry.
 */
int aufs_read_and_write_lock2_link(struct dentry *dentry,
				   struct dentry *src_dentry, int flags)
{
	int err;

	err = aufs_si_read_lock_noplm(dentry->d_sb, flags);
	if (unlikely(err))
		goto out;

	di_write_lock2_child_link(dentry, src_dentry);
	err = aufs_lock2_test_gen(dentry, src_dentry, flags);
	if (unlikely(err))
		aufs_read_and_write_unlock2_link(dentry, src_dentry);

out:
	return err;
}

void aufs_read_and_write_unlock2_link(struct dentry *dentry,
				      struct dentry *src_dentry)
{
	di_write_unlock2_child_link(dentry, src_dentry);
	si_read_unlock(dentry->d_sb);
}
