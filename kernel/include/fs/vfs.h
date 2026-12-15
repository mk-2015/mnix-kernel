#pragma once

#include <common.h>
#include <sync/mutex.h>

/* =========================================================================
 * Seek "whence" constants
 * ========================================================================= */
#ifndef SEEK_SET
#define SEEK_SET 0
#endif
#ifndef SEEK_CUR
#define SEEK_CUR 1
#endif
#ifndef SEEK_END
#define SEEK_END 2
#endif

/* =========================================================================
 * File open / status flags (file_t.flags & vfs_open flags)
 * ========================================================================= */
#ifndef O_ACCMODE
#define O_ACCMODE   0x0003u
#endif
#ifndef O_RDONLY
#define O_RDONLY    0x0000u
#endif
#ifndef O_WRONLY
#define O_WRONLY    0x0001u
#endif
#ifndef O_RDWR
#define O_RDWR      0x0002u
#endif
#ifndef O_CREAT
#define O_CREAT     0x0040u
#endif
#ifndef O_EXCL
#define O_EXCL      0x0080u
#endif
#ifndef O_TRUNC
#define O_TRUNC     0x0200u
#endif
#ifndef O_APPEND
#define O_APPEND    0x0400u
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK  0x0800u
#endif
#ifndef O_DIRECTORY
#define O_DIRECTORY 0x10000u
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC   0x80000u
#endif

/* =========================================================================
 * Inode mode file-type bits (inode_t.mode & vfs_open mode)
 * ========================================================================= */
#ifndef S_IFMT
#define S_IFMT      0170000u
#endif
#ifndef S_IFSOCK
#define S_IFSOCK    0140000u
#endif
#ifndef S_IFLNK
#define S_IFLNK     0120000u
#endif
#ifndef S_IFREG
#define S_IFREG     0100000u
#endif
#ifndef S_IFBLK
#define S_IFBLK     0060000u
#endif
#ifndef S_IFDIR
#define S_IFDIR     0040000u
#endif
#ifndef S_IFCHR
#define S_IFCHR     0020000u
#endif
#ifndef S_IFIFO
#define S_IFIFO     0010000u
#endif

#ifndef S_ISREG
#define S_ISREG(m)  (((m) & S_IFMT) == S_IFREG)
#endif
#ifndef S_ISDIR
#define S_ISDIR(m)  (((m) & S_IFMT) == S_IFDIR)
#endif
#ifndef S_ISCHR
#define S_ISCHR(m)  (((m) & S_IFMT) == S_IFCHR)
#endif
#ifndef S_ISBLK
#define S_ISBLK(m)  (((m) & S_IFMT) == S_IFBLK)
#endif
#ifndef S_ISFIFO
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#endif
#ifndef S_ISLNK
#define S_ISLNK(m)  (((m) & S_IFMT) == S_IFLNK)
#endif
#ifndef S_ISSOCK
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
#endif

/* =========================================================================
 * Filesystem, mount, inode & attribute flags
 * ========================================================================= */
#define FS_REQUIRES_DEV  (1u << 0)  /* Needs a backing block device */
#define FS_VIRTUAL       (1u << 1)  /* Memory/kernel-backed (e.g., ramfs, tmpfs, devfs) */
#define FS_NO_DEV        (1u << 2)  /* Does not bind to a block device node */
#define FS_SINGLETON     (1u << 3)  /* Single shared superblock instance */

#define MS_RDONLY        (1u << 0)  /* Read-only mount */
#define MS_NOSUID        (1u << 1)  /* Ignore setuid/setgid bits */
#define MS_NODEV         (1u << 2)  /* Disallow access to device special files */
#define MS_NOEXEC        (1u << 3)  /* Disallow program execution */
#define MS_SYNCHRONOUS   (1u << 4)  /* Synchronous writes */
#define MS_REMOUNT       (1u << 5)  /* Update flags on an existing mount */
#define MS_NODIRATIME    (1u << 6)  /* Do not update directory access times */
#define MS_NOATIME       (1u << 7)  /* Do not update file access times */

#define VFS_I_DIRTY      (1u << 0)  /* Metadata/data modified since sync */
#define VFS_I_SYNC       (1u << 1)  /* Writeback in progress */
#define VFS_I_FREEING    (1u << 2)  /* Teardown / destruction in progress */
#define VFS_I_STATIC     (1u << 3)  /* Static/pre-allocated inode; do not kfree */

#define ATTR_MODE        (1u << 0)
#define ATTR_UID         (1u << 1)
#define ATTR_GID         (1u << 2)
#define ATTR_SIZE        (1u << 3)
#define ATTR_ATIME       (1u << 4)
#define ATTR_MTIME       (1u << 5)
#define ATTR_CTIME       (1u << 6)

/* Adjust or remove these if already provided by <common.h> or dedicated headers */
typedef long int           off_t;
typedef long int           ssize_t;
typedef long unsigned int  dev_t;

typedef struct list_node {
    struct list_node *prev;
    struct list_node *next;
} list_node_t;

typedef struct statvfs {
    uint64_t f_bsize;
    uint64_t f_frsize;
    uint64_t f_blocks;
    uint64_t f_bfree;
    uint64_t f_bavail;
    uint64_t f_files;
    uint64_t f_ffree;
    uint64_t f_favail;
    uint64_t f_fsid;
    uint64_t f_flag;
    uint64_t f_namemax;
} statvfs_t;

typedef struct iattr {
    uint32_t valid;
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    uint64_t size;
    uint64_t atime;
    uint64_t mtime;
    uint64_t ctime;
} iattr_t;

/* Forward declarations for mutually referencing VFS types */
typedef struct superblock      superblock_t;
typedef struct inode           inode_t;
typedef struct file            file_t;
typedef struct filesystem_type filesystem_type_t;

typedef struct superblock_ops {
    inode_t *(*alloc_inode)(superblock_t *sb);
    void     (*destroy_inode)(inode_t *inode);
    int      (*write_inode)(inode_t *inode, int wait);
    int      (*sync_fs)(superblock_t *sb, int wait);
    int      (*statfs)(superblock_t *sb, statvfs_t *buf);
    void     (*put_super)(superblock_t *sb);
} superblock_ops_t;

typedef struct filesystem_type {
    const char         *name;
    uint32_t            flags;
    superblock_t     *(*mount)(filesystem_type_t *fs_type, uint32_t flags,
                               const char *dev_name, void *data);
    void              (*kill_sb)(superblock_t *sb);
    list_node_t         list;
} filesystem_type_t;

typedef struct superblock {
    uint32_t                 block_size;
    uint8_t                  block_size_bits;
    uint32_t                 magic;
    uint32_t                 flags;
    uint64_t                 max_file_size;

    inode_t                 *root;
    dev_t                    dev;
    void                    *bdev;

    uint32_t                 refcount;
    mutex_t                  lock;
    list_node_t              list;

    const filesystem_type_t *type;
    const superblock_ops_t  *s_ops;
    void                    *fs_private;
} superblock_t;

typedef int (*vfs_dirent_cb_t)(const char *name, uint64_t ino, uint32_t mode, void *ctx);

typedef struct inode_ops {
    int     (*lookup)(inode_t *dir, const char *name, inode_t **res);
    int     (*create)(inode_t *dir, const char *name, uint32_t mode, inode_t **res);
    int     (*mkdir)(inode_t *dir, const char *name, uint32_t mode, inode_t **res);
    int     (*mknod)(inode_t *dir, const char *name, uint32_t mode, dev_t dev);
    int     (*symlink)(inode_t *dir, const char *name, const char *target);
    int     (*unlink)(inode_t *dir, const char *name);
    int     (*rmdir)(inode_t *dir, const char *name);
    int     (*rename)(inode_t *old_dir, const char *old_name,
                      inode_t *new_dir, const char *new_name);
    ssize_t (*readlink)(inode_t *inode, char *buf, size_t size);
    int     (*truncate)(inode_t *inode, uint64_t new_size);
    int     (*setattr)(inode_t *inode, const iattr_t *attr);
    int     (*readdir)(inode_t *dir, vfs_dirent_cb_t cb, void *ctx);
} inode_ops_t;

typedef struct file_ops {
    int     (*open)(inode_t *inode, file_t *file);
    int     (*release)(inode_t *inode, file_t *file);
    ssize_t (*read)(file_t *file, void *buf, size_t count);
    ssize_t (*write)(file_t *file, const void *buf, size_t count);
    off_t   (*llseek)(file_t *file, off_t offset, int whence);
    long    (*ioctl)(file_t *file, unsigned long cmd, unsigned long arg);
} file_ops_t;

typedef struct inode {
    uint64_t               ino;
    uint32_t               mode;
    uint32_t               nlink;
    uint32_t               uid;
    uint32_t               gid;
    uint64_t               size;
    uint64_t               blocks;
    uint64_t               atime;
    uint64_t               mtime;
    uint64_t               ctime;

    dev_t                  dev;          /* Owning filesystem / mount device ID */
    dev_t                  rdev;         /* Character/block device ID (e.g. vtty0..255) */

    uint32_t               refcount;
    uint32_t               flags;
    mutex_t                lock;         /* Protects metadata/size; never held across sleep */

    void                  *fpv;          /* Filesystem-private inode data */
    superblock_t          *sb;
    const file_ops_t      *f_ops;
    const inode_ops_t     *i_ops;
} inode_t;

typedef struct file {
    inode_t               *inode;        /* Backing inode */
    const file_ops_t      *f_ops;        /* Dispatch table for this open handle */
    uint64_t               pos;          /* Current byte offset for seekable streams */
    uint32_t               flags;        /* Open flags (O_RDONLY, O_WRONLY, O_RDWR, O_NONBLOCK, etc.) */
    uint32_t               refcount;     /* Shared across dup() / fork() */
    mutex_t                lock;         /* Protects pos/handle state; acquire after inode->lock if both needed */
    void                  *private_data; /* Per-open state (e.g., vtty master/slave role & ring context) */
} file_t;

typedef struct vfs_mount {
    char             *prefix;     /* Normalized mount prefix without trailing slash, e.g., "/dev" or "/" */
    superblock_t     *sb;
    struct vfs_mount *next;
} vfs_mount_t;

/* Filesystem registration & mounting */
void               vfs_init(void);
int                vfs_register_fs(filesystem_type_t *fs_type);
filesystem_type_t *vfs_find_fs(const char *name);
int                vfs_mount(const char *fs_name, const char *prefix,
                             uint32_t flags, const char *dev_name, void *data);
vfs_mount_t       *vfs_resolve_mount(const char *path, const char **rel_path);

/* Path lookup & file operations */
int                vfs_lookup(const char *path, inode_t **out_inode);
file_t            *vfs_open(const char *path, uint32_t flags, uint32_t mode);
int                vfs_close(file_t *file);
ssize_t            vfs_read(file_t *file, void *buf, size_t count);
ssize_t            vfs_write(file_t *file, const void *buf, size_t count);
off_t              vfs_lseek(file_t *file, off_t offset, int whence);
long               vfs_ioctl(file_t *file, unsigned long cmd, unsigned long arg);

/* Namespace, metadata & superblock operations */
int                vfs_mkdir(const char *path, uint32_t mode);
int                vfs_mknod(const char *path, uint32_t mode, dev_t dev);
int                vfs_symlink(const char *path, const char *target);
ssize_t            vfs_readlink(const char *path, char *buf, size_t size);
int                vfs_unlink(const char *path);
int                vfs_rmdir(const char *path);
int                vfs_rename(const char *old_path, const char *new_path);
int                vfs_truncate(const char *path, uint64_t new_size);
int                vfs_setattr(const char *path, const iattr_t *attr);
int                vfs_statfs(const char *path, statvfs_t *buf);
int                vfs_sync(int wait);
int                vfs_list(const char *path);
ssize_t            vfs_readdir(file_t *file, vfs_dirent_cb_t cb, void *ctx);

typedef void (*vfs_fs_init_fn_t)(void);

#define VFS_REGISTER_FS_INIT(fn) \
    static const vfs_fs_init_fn_t __attribute__((used, section(".vfs_fs_init"))) __vfs_init_##fn = (fn)