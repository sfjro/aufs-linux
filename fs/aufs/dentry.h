/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2005-2026 Junjiro R. Okajima
 */

/*
 * lookup and dentry operations
 */

#ifndef __AUFS_DENTRY_H__
#define __AUFS_DENTRY_H__

#ifdef __KERNEL__

#include <linux/dcache.h>
#include "dirren.h"
#include "inodeinfo.h"
#include "rwsem.h"

struct au_hdentry {
	struct dentry		*hd_dentry;
	aufs_bindex_t		hd_id;
};

struct au_dinfo {
	atomic_t		di_generation;

	struct au_rwsem		di_rwsem;
	aufs_bindex_t		di_btop, di_bbot, di_bwh, di_bdiropq;
	unsigned char		di_tmpfile; /* to allow the different name */
	struct au_hdentry	*di_hdentry;
	struct file		*di_htmpfile;
	struct rcu_head		rcu;
} ____cacheline_aligned_in_smp;

/* ---------------------------------------------------------------------- */

/* flags for au_lkup_dentry() */
#define AuLkup_ALLOW_NEG	BIT(0)
#define AuLkup_IGNORE_PERM	BIT(1)
#define AuLkup_DIRREN		BIT(2)
#define au_ftest_lkup(flags, name)	((flags) & AuLkup_##name)
#define au_fset_lkup(flags, name) \
	do { (flags) |= AuLkup_##name; } while (0)
#define au_fclr_lkup(flags, name) \
	do { (flags) &= ~AuLkup_##name; } while (0)

#ifndef CONFIG_AUFS_DIRREN
#undef AuLkup_DIRREN
#define AuLkup_DIRREN 0
#endif

struct au_do_lookup_args {
	unsigned int		flags;
	mode_t			type;
	struct qstr		whname;
	const struct qstr	*name;
	struct au_dr_lookup	dirren;
};

/* ---------------------------------------------------------------------- */

/* dentry.c */
extern const struct dentry_operations aufs_dop, aufs_dop_noreval;
struct au_branch;
struct dentry *au_sio_lkup_one(const struct mnt_idmap *idmap,
			       const struct qstr *name, struct path *ppath);
int au_h_verify(struct dentry *h_dentry, unsigned int udba, struct inode *h_dir,
		struct dentry *h_parent, struct au_branch *br);

int au_lkup_dentry(struct dentry *dentry, aufs_bindex_t btop,
		   unsigned int flags);
int au_lkup_neg(struct dentry *dentry, aufs_bindex_t bindex, int wh);
int au_refresh_dentry(struct dentry *dentry, struct dentry *parent);
int au_reval_dpath(struct dentry *dentry, unsigned int sigen);
void au_refresh_dop(struct dentry *dentry, int force_reval);

/* dinfo.c */
static inline struct au_dinfo *au_di(struct dentry *dentry);

/*
 * the dinfo lock.  The iinfo locks, AuIiRwsem(), AuIiRwsemD() and
 * AuIiRwsemF(), are in inodeinfo.h.
 */
#define AuDiRwsem(d)	(&au_di(d)->di_rwsem)

void au_di_init_once(void *_di);
struct au_dinfo *au_di_alloc(struct super_block *sb, unsigned int lsc);
void au_di_free(struct au_dinfo *dinfo);
void au_di_swap(struct au_dinfo *a, struct au_dinfo *b);
void au_di_cp(struct au_dinfo *dst, struct au_dinfo *src);
/* returns 0 with the new dinfo write-locked */
int au_di_init(struct dentry *dentry)
	__cond_acquires(0, AuDiRwsem(dentry));
void au_di_fin(struct dentry *dentry);
int au_di_realloc(struct au_dinfo *dinfo, int nbr, int may_shrink);

/*
 * do_di_*() lock the dinfo only, and do_di_ii_*() lock the iinfo too and the
 * dentry must be positive.  The callers should use the entry macros below.
 */
void do_di_read_lock(struct dentry *d, unsigned int lsc)
	__acquires_shared(AuDiRwsem(d));
void do_di_read_unlock(struct dentry *d)
	__releases_shared(AuDiRwsem(d));
void do_di_downgrade_lock(struct dentry *d)
	__releases(AuDiRwsem(d)) __acquires_shared(AuDiRwsem(d));
void do_di_write_lock(struct dentry *d, unsigned int lsc)
	__acquires(AuDiRwsem(d));
void do_di_write_unlock(struct dentry *d)
	__releases(AuDiRwsem(d));
void do_di_ii_read_lock(struct dentry *d, unsigned int lsc)
	__acquires_shared(AuDiRwsem(d), AuIiRwsemD(d));
void do_di_ii_read_unlock(struct dentry *d)
	__releases_shared(AuDiRwsem(d), AuIiRwsemD(d));
void do_di_ii_downgrade_lock(struct dentry *d)
	__releases(AuDiRwsem(d), AuIiRwsemD(d))
	__acquires_shared(AuDiRwsem(d), AuIiRwsemD(d));
void do_di_ii_write_lock(struct dentry *d, unsigned int lsc)
	__acquires(AuDiRwsem(d), AuIiRwsemD(d));
void do_di_ii_write_unlock(struct dentry *d)
	__releases(AuDiRwsem(d), AuIiRwsemD(d));

/* link(2), the new negative @dentry and its positive @src_dentry */
void di_write_lock2_child_link(struct dentry *dentry, struct dentry *src_dentry)
	__acquires(AuDiRwsem(dentry))
	__acquires(AuDiRwsem(src_dentry), AuIiRwsemD(src_dentry));
void di_write_unlock2_child_link(struct dentry *dentry,
				 struct dentry *src_dentry)
	__releases(AuDiRwsem(dentry))
	__releases(AuDiRwsem(src_dentry), AuIiRwsemD(src_dentry));

/*
 * rename(2), the dst dentry whose iinfo is locked only when positive (not
 * described), and the positive src dentry
 */
void di_write_lock2_child_rename(struct dentry *dst, struct dentry *src,
				 int isdir)
	__acquires(AuDiRwsem(dst))
	__acquires(AuDiRwsem(src), AuIiRwsemD(src));
void di_write_unlock2_child_rename(struct dentry *dst, struct dentry *src)
	__releases(AuDiRwsem(dst))
	__releases(AuDiRwsem(src), AuIiRwsemD(src));

/* parents, always positive */
void di_write_lock2_parent(struct dentry *d1, struct dentry *d2, int isdir)
	__acquires(AuDiRwsem(d1), AuIiRwsemD(d1))
	__acquires(AuDiRwsem(d2), AuIiRwsemD(d2));
void di_write_unlock2_parent(struct dentry *d1, struct dentry *d2)
	__releases(AuDiRwsem(d1), AuIiRwsemD(d1))
	__releases(AuDiRwsem(d2), AuIiRwsemD(d2));

/*
 * transitional, for AuLock_IPOS: the iinfo is locked only for a positive
 * dentry, which is not described for context analysis.
 */
void di_read_lock_do_ipos(struct dentry *d, int flags, unsigned int lsc)
	__acquires_shared(AuDiRwsem(d));
void di_read_unlock_do_ipos(struct dentry *d, int flags)
	__releases_shared(AuDiRwsem(d));
void di_downgrade_lock_do_ipos(struct dentry *d, int flags)
	__releases(AuDiRwsem(d)) __acquires_shared(AuDiRwsem(d));
void di_write_lock_do_ipos(struct dentry *d, unsigned int lsc)
	__acquires(AuDiRwsem(d));
void di_write_unlock_do_ipos(struct dentry *d)
	__releases(AuDiRwsem(d));

struct dentry *au_h_dptr(struct dentry *dentry, aufs_bindex_t bindex);
struct dentry *au_h_d_alias(struct dentry *dentry, aufs_bindex_t bindex);
aufs_bindex_t au_dbtail(struct dentry *dentry);
aufs_bindex_t au_dbtaildir(struct dentry *dentry);

void au_set_h_dptr(struct dentry *dentry, aufs_bindex_t bindex,
		   struct dentry *h_dentry);
int au_digen_test(struct dentry *dentry, unsigned int sigen);
int au_dbrange_test(struct dentry *dentry);
void au_update_digen(struct dentry *dentry);
void au_update_dbrange(struct dentry *dentry, int do_put_zero);
void au_update_dbtop(struct dentry *dentry);
void au_update_dbbot(struct dentry *dentry);
int au_find_dbindex(struct dentry *dentry, struct dentry *h_dentry);

/* ---------------------------------------------------------------------- */

static inline struct au_dinfo *au_di(struct dentry *dentry)
{
	return dentry->d_fsdata;
}

/* ---------------------------------------------------------------------- */

/* lock subclass for dinfo */
enum {
	AuLsc_DI_CHILD,		/* child first */
	AuLsc_DI_CHILD2,	/* rename(2), link(2), and cpup at hnotify */
	AuLsc_DI_CHILD3,	/* copyup dirs */
	AuLsc_DI_PARENT,
	AuLsc_DI_PARENT2,
	AuLsc_DI_PARENT3,
	AuLsc_DI_TMP		/* temp for replacing dinfo */
};

/*
 * Entry points of the dinfo lock.  @flags must be a constant, which selects
 * the function at compile time:
 * - AuLock_IR (read) / AuLock_IW (write): lock the iinfo too, and the
 *   dentry must be positive.
 * - neither: lock the dinfo only.
 * di_downgrade_lock() with AuLock_IR downgrades the iinfo too, and with
 * AuLock_IW leaves it write-locked.
 */
#define di_read_lock(__d, __flags, __lsc) do {				\
	struct dentry *_d = (__d);					\
	const int _flags = (__flags);					\
	unsigned int _lsc = (__lsc);					\
									\
	BUILD_BUG_ON(!__builtin_constant_p(__flags));			\
	if (au_ftest_lock(_flags, IPOS))				\
		di_read_lock_do_ipos(_d, _flags, _lsc);			\
	else if (au_ftest_lock(_flags, IR))				\
		do_di_ii_read_lock(_d, _lsc);				\
	else								\
		do_di_read_lock(_d, _lsc);				\
} while (0)

#define di_read_unlock(__d, __flags) do {				\
	struct dentry *_d = (__d);					\
	const int _flags = (__flags);					\
									\
	BUILD_BUG_ON(!__builtin_constant_p(__flags));			\
	if (au_ftest_lock(_flags, IPOS))				\
		di_read_unlock_do_ipos(_d, _flags);			\
	else if (au_ftest_lock(_flags, IR))				\
		do_di_ii_read_unlock(_d);				\
	else								\
		do_di_read_unlock(_d);					\
} while (0)

#define di_downgrade_lock(__d, __flags) do {				\
	struct dentry *_d = (__d);					\
	const int _flags = (__flags);					\
									\
	BUILD_BUG_ON(!__builtin_constant_p(__flags));			\
	if (au_ftest_lock(_flags, IPOS))				\
		di_downgrade_lock_do_ipos(_d, _flags);			\
	else if (au_ftest_lock(_flags, IR))				\
		do_di_ii_downgrade_lock(_d);				\
	else								\
		do_di_downgrade_lock(_d);				\
} while (0)

#define di_write_lock(__d, __flags, __lsc) do {				\
	struct dentry *_d = (__d);					\
	const int _flags = (__flags);					\
	unsigned int _lsc = (__lsc);					\
									\
	BUILD_BUG_ON(!__builtin_constant_p(__flags));			\
	if (au_ftest_lock(_flags, IPOS))				\
		di_write_lock_do_ipos(_d, _lsc);			\
	else if (au_ftest_lock(_flags, IW))				\
		do_di_ii_write_lock(_d, _lsc);				\
	else								\
		do_di_write_lock(_d, _lsc);				\
} while (0)

#define di_write_unlock(__d, __flags) do {				\
	struct dentry *_d = (__d);					\
	const int _flags = (__flags);					\
									\
	BUILD_BUG_ON(!__builtin_constant_p(__flags));			\
	if (au_ftest_lock(_flags, IPOS))				\
		di_write_unlock_do_ipos(_d);				\
	else if (au_ftest_lock(_flags, IW))				\
		do_di_ii_write_unlock(_d);				\
	else								\
		do_di_write_unlock(_d);					\
} while (0)

#define di_read_lock_child(d, flags)	di_read_lock(d, flags, AuLsc_DI_CHILD)
#define di_read_lock_child2(d, flags)	di_read_lock(d, flags, AuLsc_DI_CHILD2)
#define di_read_lock_child3(d, flags)	di_read_lock(d, flags, AuLsc_DI_CHILD3)
#define di_read_lock_parent(d, flags)	di_read_lock(d, flags, AuLsc_DI_PARENT)
#define di_read_lock_parent2(d, flags) \
	di_read_lock(d, flags, AuLsc_DI_PARENT2)
#define di_read_lock_parent3(d, flags) \
	di_read_lock(d, flags, AuLsc_DI_PARENT3)
#define di_write_lock_child(d, flags)	di_write_lock(d, flags, AuLsc_DI_CHILD)
#define di_write_lock_child2(d, flags) \
	di_write_lock(d, flags, AuLsc_DI_CHILD2)
#define di_write_lock_child3(d, flags) \
	di_write_lock(d, flags, AuLsc_DI_CHILD3)
#define di_write_lock_parent(d, flags) \
	di_write_lock(d, flags, AuLsc_DI_PARENT)
#define di_write_lock_parent2(d, flags) \
	di_write_lock(d, flags, AuLsc_DI_PARENT2)
#define di_write_lock_parent3(d, flags) \
	di_write_lock(d, flags, AuLsc_DI_PARENT3)

/*
 * write-lock/unlock the dinfo and iinfo of @d unless it is @held, whose
 * locks the caller already holds.  Used while walking up the ancestors
 * (always positive); which one is locked depends on the dentry identity, so
 * not described for context analysis.
 */
static inline void di_write_lock_unless(struct dentry *d, struct dentry *held,
					unsigned int lsc)
	__context_unsafe(/* depends on d != held */)
{
	if (d != held)
		do_di_ii_write_lock(d, lsc);
}

static inline void di_write_unlock_unless(struct dentry *d,
					  struct dentry *held)
	__context_unsafe(/* depends on d != held */)
{
	if (d != held)
		do_di_ii_write_unlock(d);
}

/* release a dinfo from au_di_alloc() which was never published */
static inline void au_di_tmp_unlock(struct au_dinfo *dinfo)
	__context_unsafe(/* locked by au_di_alloc() */)
{
	au_rw_write_unlock(&dinfo->di_rwsem);
}

#define DiMustNoWaiters(d)	AuRwMustNoWaiters(AuDiRwsem(d))
#define DiMustAnyLock(d)	AuRwMustAnyLock(AuDiRwsem(d))
#define DiMustWriteLock(d)	AuRwMustWriteLock(AuDiRwsem(d))

/* ---------------------------------------------------------------------- */

/* todo: memory barrier? */
static inline unsigned int au_digen(struct dentry *d)
{
	return atomic_read(&au_di(d)->di_generation);
}

static inline void au_h_dentry_init(struct au_hdentry *hdentry)
{
	hdentry->hd_dentry = NULL;
}

static inline struct au_hdentry *au_hdentry(struct au_dinfo *di,
					    aufs_bindex_t bindex)
{
	return di->di_hdentry + bindex;
}

static inline void au_hdput(struct au_hdentry *hd)
{
	if (hd)
		dput(hd->hd_dentry);
}

static inline aufs_bindex_t au_dbtop(struct dentry *dentry)
{
	DiMustAnyLock(dentry);
	return au_di(dentry)->di_btop;
}

static inline aufs_bindex_t au_dbbot(struct dentry *dentry)
{
	DiMustAnyLock(dentry);
	return au_di(dentry)->di_bbot;
}

static inline aufs_bindex_t au_dbwh(struct dentry *dentry)
{
	DiMustAnyLock(dentry);
	return au_di(dentry)->di_bwh;
}

static inline aufs_bindex_t au_dbdiropq(struct dentry *dentry)
{
	DiMustAnyLock(dentry);
	return au_di(dentry)->di_bdiropq;
}

/* todo: hard/soft set? */
static inline void au_set_dbtop(struct dentry *dentry, aufs_bindex_t bindex)
{
	DiMustWriteLock(dentry);
	au_di(dentry)->di_btop = bindex;
}

static inline void au_set_dbbot(struct dentry *dentry, aufs_bindex_t bindex)
{
	DiMustWriteLock(dentry);
	au_di(dentry)->di_bbot = bindex;
}

static inline void au_set_dbwh(struct dentry *dentry, aufs_bindex_t bindex)
{
	DiMustWriteLock(dentry);
	/* dbwh can be outside of btop - bbot range */
	au_di(dentry)->di_bwh = bindex;
}

static inline void au_set_dbdiropq(struct dentry *dentry, aufs_bindex_t bindex)
{
	DiMustWriteLock(dentry);
	au_di(dentry)->di_bdiropq = bindex;
}

/* ---------------------------------------------------------------------- */

#ifdef CONFIG_AUFS_HNOTIFY
static inline void au_digen_dec(struct dentry *d)
{
	atomic_dec(&au_di(d)->di_generation);
}

static inline void au_hn_di_reinit(struct dentry *dentry)
{
	dentry->d_fsdata = NULL;
}
#else
AuStubVoid(au_hn_di_reinit, struct dentry *dentry __maybe_unused)
#endif /* CONFIG_AUFS_HNOTIFY */

#endif /* __KERNEL__ */
#endif /* __AUFS_DENTRY_H__ */
