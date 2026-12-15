#include <fs/vfs.h>
#include <sync/mutex.h>
#include <printk.h>
#include <util.h>
#include <mm/heap.h>

#define VFS_MAX_FS_TYPES 32
#define VFS_NAME_MAX     255
#define VFS_PATH_MAX     4096

static mutex_t            vfs_registry_lock = MUTEX_INIT_STATIC;
static filesystem_type_t *vfs_fs_table[VFS_MAX_FS_TYPES];
static size_t             vfs_fs_count = 0;

static mutex_t            vfs_mount_lock = MUTEX_INIT_STATIC;
static vfs_mount_t       *vfs_mounts = NULL;
static bool               vfs_ready = false;

extern const vfs_fs_init_fn_t __start_vfs_fs_init[];
extern const vfs_fs_init_fn_t __stop_vfs_fs_init[];

/* =========================================================================
 * Reference count & mount helpers
 * ========================================================================= */

static void vfs_inode_get(inode_t *inode)
{
    if (!inode) {
        return;
    }
    mutex_lock(&inode->lock);
    inode->refcount++;
    mutex_unlock(&inode->lock);
}

static void vfs_inode_put(inode_t *inode)
{
    if (!inode) {
        return;
    }

    mutex_lock(&inode->lock);
    if (inode->refcount > 0) {
        inode->refcount--;
    }
    uint32_t rem = inode->refcount;
    bool is_static = (inode->flags & VFS_I_STATIC) != 0;
    superblock_t *sb = inode->sb;
    mutex_unlock(&inode->lock);

    if (rem == 0 && !is_static && sb && sb->s_ops && sb->s_ops->destroy_inode) {
        sb->s_ops->destroy_inode(inode);
    }
}

static char *vfs_dup_prefix(const char *prefix)
{
    if (!prefix || prefix[0] != '/') {
        return NULL;
    }

    size_t len = k_strlen(prefix);
    while (len > 1 && prefix[len - 1] == '/') {
        len--;
    }

    char *out = (char *)kmalloc(len + 1);
    if (!out) {
        return NULL;
    }
    k_memcpy(out, prefix, len);
    out[len] = '\0';
    return out;
}

static bool vfs_prefix_matches(const char *path, const char *prefix)
{
    if (!path || !prefix || path[0] != '/' || prefix[0] != '/') {
        return false;
    }
    if (prefix[1] == '\0') {
        return true;
    }

    size_t plen = k_strlen(prefix);
    if (k_strncmp(path, prefix, plen) != 0) {
        return false;
    }
    return path[plen] == '\0' || path[plen] == '/';
}

static vfs_mount_t *vfs_find_exact_mount_unlocked(const char *norm_prefix)
{
    for (vfs_mount_t *cur = vfs_mounts; cur != NULL; cur = cur->next) {
        if (k_strcmp(cur->prefix, norm_prefix) == 0) {
            return cur;
        }
    }
    return NULL;
}

/* =========================================================================
 * Registration & mounting
 * ========================================================================= */

void vfs_init(void)
{
    mutex_lock(&vfs_registry_lock);
    k_memset(vfs_fs_table, 0, sizeof(vfs_fs_table));
    vfs_fs_count = 0;
    mutex_unlock(&vfs_registry_lock);

    for (const vfs_fs_init_fn_t *fn = __start_vfs_fs_init; fn < __stop_vfs_fs_init; fn++) {
        if (*fn) {
            (*fn)();
        }
    }

    mutex_lock(&vfs_mount_lock);
    vfs_mounts = NULL;
    vfs_ready = true;
    mutex_unlock(&vfs_mount_lock);
}

int vfs_register_fs(filesystem_type_t *fs_type)
{
    if (!fs_type || !fs_type->name || !fs_type->mount) {
        return -1;
    }

    mutex_lock(&vfs_registry_lock);
    for (size_t i = 0; i < vfs_fs_count; i++) {
        if (vfs_fs_table[i] && k_strcmp(vfs_fs_table[i]->name, fs_type->name) == 0) {
            mutex_unlock(&vfs_registry_lock);
            return -1;
        }
    }

    if (vfs_fs_count >= VFS_MAX_FS_TYPES) {
        mutex_unlock(&vfs_registry_lock);
        return -1;
    }

    vfs_fs_table[vfs_fs_count++] = fs_type;
    mutex_unlock(&vfs_registry_lock);
    return 0;
}

filesystem_type_t *vfs_find_fs(const char *name)
{
    if (!name) {
        return NULL;
    }

    mutex_lock(&vfs_registry_lock);
    for (size_t i = 0; i < vfs_fs_count; i++) {
        if (vfs_fs_table[i] && k_strcmp(vfs_fs_table[i]->name, name) == 0) {
            filesystem_type_t *found = vfs_fs_table[i];
            mutex_unlock(&vfs_registry_lock);
            return found;
        }
    }
    mutex_unlock(&vfs_registry_lock);
    return NULL;
}

int vfs_mount(const char *fs_name, const char *prefix,
              uint32_t flags, const char *dev_name, void *data)
{
    if (!vfs_ready || !fs_name || !prefix) {
        return -1;
    }

    filesystem_type_t *fs_type = vfs_find_fs(fs_name);
    if (!fs_type) {
        return -1;
    }

    char *norm_prefix = vfs_dup_prefix(prefix);
    if (!norm_prefix) {
        return -1;
    }

    mutex_lock(&vfs_mount_lock);
    vfs_mount_t *existing = vfs_find_exact_mount_unlocked(norm_prefix);
    if (existing) {
        if (flags & MS_REMOUNT) {
            if (existing->sb) {
                existing->sb->flags = flags;
            }
            mutex_unlock(&vfs_mount_lock);
            kfree(norm_prefix);
            return 0;
        }
        mutex_unlock(&vfs_mount_lock);
        kfree(norm_prefix);
        return -1;
    }
    mutex_unlock(&vfs_mount_lock);

    superblock_t *sb = fs_type->mount(fs_type, flags, dev_name, data);
    if (!sb || !sb->root) {
        kfree(norm_prefix);
        return -1;
    }

    vfs_mount_t *m = (vfs_mount_t *)kmalloc(sizeof(vfs_mount_t));
    if (!m) {
        if (fs_type->kill_sb) {
            fs_type->kill_sb(sb);
        } else if (sb->s_ops && sb->s_ops->put_super) {
            sb->s_ops->put_super(sb);
        }
        kfree(norm_prefix);
        return -1;
    }

    m->prefix = norm_prefix;
    m->sb = sb;

    mutex_lock(&vfs_mount_lock);
    m->next = vfs_mounts;
    vfs_mounts = m;
    mutex_unlock(&vfs_mount_lock);
    return 0;
}

vfs_mount_t *vfs_resolve_mount(const char *path, const char **rel_path)
{
    if (!path || path[0] != '/') {
        return NULL;
    }

    mutex_lock(&vfs_mount_lock);
    vfs_mount_t *best = NULL;
    size_t best_len = 0;

    for (vfs_mount_t *cur = vfs_mounts; cur != NULL; cur = cur->next) {
        if (!vfs_prefix_matches(path, cur->prefix)) {
            continue;
        }
        size_t plen = (cur->prefix[0] == '/' && cur->prefix[1] == '\0')
                        ? 0
                        : k_strlen(cur->prefix);
        if (!best || plen >= best_len) {
            best = cur;
            best_len = plen;
        }
    }
    mutex_unlock(&vfs_mount_lock);

    if (!best) {
        return NULL;
    }

    if (rel_path) {
        const char *sub = path + best_len;
        *rel_path = (sub[0] == '\0') ? "/" : sub;
    }

    return best;
}

/* =========================================================================
 * Path resolution & lookup
 * ========================================================================= */

static int vfs_lookup_parent(const char *path, inode_t **out_dir, char *name_buf, size_t name_cap)
{
    if (!path || path[0] != '/' || !out_dir || !name_buf || name_cap == 0) {
        return -1;
    }

    size_t len = k_strlen(path);
    while (len > 1 && path[len - 1] == '/') {
        len--;
    }
    if (len <= 1) {
        return -1;
    }

    size_t slash_idx = len - 1;
    while (slash_idx > 0 && path[slash_idx] != '/') {
        slash_idx--;
    }

    size_t leaf_len = len - (slash_idx + 1);
    if (leaf_len == 0 || leaf_len >= name_cap) {
        return -1;
    }
    k_memcpy(name_buf, path + slash_idx + 1, leaf_len);
    name_buf[leaf_len] = '\0';

    if (k_strcmp(name_buf, ".") == 0 || k_strcmp(name_buf, "..") == 0) {
        return -1;
    }

    size_t parent_len = (slash_idx == 0) ? 1 : slash_idx;
    char *parent_path = (char *)kmalloc(parent_len + 1);
    if (!parent_path) {
        return -1;
    }
    k_memcpy(parent_path, path, parent_len);
    parent_path[parent_len] = '\0';

    int rc = vfs_lookup(parent_path, out_dir);
    kfree(parent_path);
    return rc;
}

int vfs_lookup(const char *path, inode_t **out_inode)
{
    if (!path || path[0] != '/' || !out_inode) {
        return -1;
    }

    const char *rel = NULL;
    vfs_mount_t *mnt = vfs_resolve_mount(path, &rel);
    if (!mnt || !mnt->sb || !mnt->sb->root) {
        return -1;
    }

    inode_t *cur = mnt->sb->root;
    vfs_inode_get(cur);

    char built[VFS_PATH_MAX];
    size_t built_len = 0;
    if (mnt->prefix[0] == '/' && mnt->prefix[1] == '\0') {
        built[0] = '\0';
        built_len = 0;
    } else {
        size_t plen = k_strlen(mnt->prefix);
        if (plen >= sizeof(built)) {
            vfs_inode_put(cur);
            return -1;
        }
        k_memcpy(built, mnt->prefix, plen);
        built[plen] = '\0';
        built_len = plen;
    }

    const char *p = rel;
    while (*p != '\0') {
        while (*p == '/') {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        const char *start = p;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        size_t comp_len = (size_t)(p - start);
        if (comp_len == 0) {
            continue;
        }

        char comp[VFS_NAME_MAX + 1];
        if (comp_len >= sizeof(comp)) {
            vfs_inode_put(cur);
            return -1;
        }
        k_memcpy(comp, start, comp_len);
        comp[comp_len] = '\0';

        if (k_strcmp(comp, ".") == 0) {
            continue;
        }

        if (!cur->i_ops || !cur->i_ops->lookup) {
            vfs_inode_put(cur);
            return -1;
        }

        inode_t *next = NULL;
        int rc = cur->i_ops->lookup(cur, comp, &next);
        vfs_inode_put(cur);
        if (rc < 0 || !next) {
            return -1;
        }
        cur = next;

        if (built_len + 1 + comp_len < sizeof(built)) {
            built[built_len++] = '/';
            k_memcpy(built + built_len, comp, comp_len);
            built_len += comp_len;
            built[built_len] = '\0';

            /* Cross into a nested mount if one is mounted at `built` */
            mutex_lock(&vfs_mount_lock);
            vfs_mount_t *sub_mnt = vfs_find_exact_mount_unlocked(built);
            inode_t *sub_root = (sub_mnt && sub_mnt->sb && sub_mnt->sb->root)
                                    ? sub_mnt->sb->root
                                    : NULL;
            mutex_unlock(&vfs_mount_lock);

            if (sub_root && sub_root != cur) {
                vfs_inode_get(sub_root);
                vfs_inode_put(cur);
                cur = sub_root;
            }
        }
    }

    *out_inode = cur;
    return 0;
}

/* =========================================================================
 * File operations
 * ========================================================================= */

file_t *vfs_open(const char *path, uint32_t flags, uint32_t mode)
{
    if (!path || path[0] != '/') {
        return NULL;
    }

    inode_t *inode = NULL;
    int found = vfs_lookup(path, &inode);

    if (found == 0 && inode) {
        if ((flags & O_CREAT) && (flags & O_EXCL)) {
            vfs_inode_put(inode);
            return NULL;
        }
    } else {
        if (!(flags & O_CREAT)) {
            return NULL;
        }

        inode_t *parent = NULL;
        char leaf[VFS_NAME_MAX + 1];
        if (vfs_lookup_parent(path, &parent, leaf, sizeof(leaf)) < 0 || !parent) {
            return NULL;
        }

        if (parent->sb && (parent->sb->flags & MS_RDONLY)) {
            vfs_inode_put(parent);
            return NULL;
        }

        if (!parent->i_ops || !parent->i_ops->create) {
            vfs_inode_put(parent);
            return NULL;
        }

        int crc = parent->i_ops->create(parent, leaf, mode, &inode);
        vfs_inode_put(parent);
        if (crc < 0 || !inode) {
            return NULL;
        }
    }

    if ((flags & O_DIRECTORY) && !S_ISDIR(inode->mode)) {
        vfs_inode_put(inode);
        return NULL;
    }

    if ((flags & O_TRUNC) && S_ISREG(inode->mode)) {
        if (inode->sb && (inode->sb->flags & MS_RDONLY)) {
            vfs_inode_put(inode);
            return NULL;
        }
        if (inode->i_ops && inode->i_ops->truncate) {
            if (inode->i_ops->truncate(inode, 0) < 0) {
                vfs_inode_put(inode);
                return NULL;
            }
        } else {
            mutex_lock(&inode->lock);
            inode->size = 0;
            mutex_unlock(&inode->lock);
        }
    }

    file_t *file = (file_t *)kmalloc(sizeof(file_t));
    if (!file) {
        vfs_inode_put(inode);
        return NULL;
    }

    k_memset(file, 0, sizeof(*file));
    mutex_init(&file->lock);
    file->inode = inode;
    file->f_ops = inode->f_ops;
    file->pos = 0;
    file->flags = flags;
    file->refcount = 1;
    file->private_data = NULL;

    if (file->f_ops && file->f_ops->open) {
        int rc = file->f_ops->open(inode, file);
        if (rc < 0) {
            vfs_inode_put(inode);
            kfree(file);
            return NULL;
        }
    }

    return file;
}

int vfs_close(file_t *file)
{
    if (!file) {
        return -1;
    }

    mutex_lock(&file->lock);
    if (file->refcount > 1) {
        file->refcount--;
        mutex_unlock(&file->lock);
        return 0;
    }
    mutex_unlock(&file->lock);

    int rc = 0;
    if (file->f_ops && file->f_ops->release) {
        rc = file->f_ops->release(file->inode, file);
    }

    vfs_inode_put(file->inode);
    kfree(file);
    return rc;
}

ssize_t vfs_read(file_t *file, void *buf, size_t count)
{
    if (!file || !buf) {
        return -1;
    }
    if ((file->flags & O_ACCMODE) == O_WRONLY) {
        return -1;
    }
    if (!file->f_ops || !file->f_ops->read) {
        return -1;
    }
    return file->f_ops->read(file, buf, count);
}

ssize_t vfs_write(file_t *file, const void *buf, size_t count)
{
    if (!file || !buf) {
        return -1;
    }
    if ((file->flags & O_ACCMODE) == O_RDONLY) {
        return -1;
    }
    if (file->inode && file->inode->sb && (file->inode->sb->flags & MS_RDONLY)) {
        return -1;
    }
    if (!file->f_ops || !file->f_ops->write) {
        return -1;
    }

    if ((file->flags & O_APPEND) && file->inode) {
        mutex_lock(&file->inode->lock);
        uint64_t end_sz = file->inode->size;
        mutex_unlock(&file->inode->lock);

        mutex_lock(&file->lock);
        file->pos = end_sz;
        mutex_unlock(&file->lock);
    }

    return file->f_ops->write(file, buf, count);
}

off_t vfs_lseek(file_t *file, off_t offset, int whence)
{
    if (!file) {
        return -1;
    }

    if (file->f_ops && file->f_ops->llseek) {
        return file->f_ops->llseek(file, offset, whence);
    }

    mutex_lock(&file->lock);
    off_t base = 0;
    switch (whence) {
    case SEEK_SET:
        base = 0;
        break;
    case SEEK_CUR:
        base = (off_t)file->pos;
        break;
    case SEEK_END:
        base = file->inode ? (off_t)file->inode->size : 0;
        break;
    default:
        mutex_unlock(&file->lock);
        return -1;
    }

    if (offset < 0 && (-offset) > base) {
        mutex_unlock(&file->lock);
        return -1;
    }

    file->pos = (uint64_t)(base + offset);
    off_t new_pos = (off_t)file->pos;
    mutex_unlock(&file->lock);
    return new_pos;
}

long vfs_ioctl(file_t *file, unsigned long cmd, unsigned long arg)
{
    if (!file || !file->f_ops || !file->f_ops->ioctl) {
        return -1;
    }
    return file->f_ops->ioctl(file, cmd, arg);
}

/* =========================================================================
 * Namespace & metadata wrappers
 * ========================================================================= */

int vfs_mkdir(const char *path, uint32_t mode)
{
    inode_t *parent = NULL;
    char leaf[VFS_NAME_MAX + 1];
    if (vfs_lookup_parent(path, &parent, leaf, sizeof(leaf)) < 0 || !parent) {
        return -1;
    }
    if (!S_ISDIR(parent->mode) || !parent->i_ops || !parent->i_ops->mkdir) {
        vfs_inode_put(parent);
        return -1;
    }

    inode_t *created = NULL;
    int rc = parent->i_ops->mkdir(parent, leaf, mode, &created);
    vfs_inode_put(parent);
    if (created) {
        vfs_inode_put(created);
    }
    return rc < 0 ? -1 : 0;
}

int vfs_mknod(const char *path, uint32_t mode, dev_t dev)
{
    inode_t *parent = NULL;
    char leaf[VFS_NAME_MAX + 1];
    if (vfs_lookup_parent(path, &parent, leaf, sizeof(leaf)) < 0 || !parent) {
        return -1;
    }
    if (parent->sb && (parent->sb->flags & MS_NODEV)) {
        vfs_inode_put(parent);
        return -1;
    }
    if (!S_ISDIR(parent->mode) || !parent->i_ops || !parent->i_ops->mknod) {
        vfs_inode_put(parent);
        return -1;
    }

    int rc = parent->i_ops->mknod(parent, leaf, mode, dev);
    vfs_inode_put(parent);
    return rc < 0 ? -1 : 0;
}

int vfs_symlink(const char *path, const char *target)
{
    if (!target) {
        return -1;
    }
    inode_t *parent = NULL;
    char leaf[VFS_NAME_MAX + 1];
    if (vfs_lookup_parent(path, &parent, leaf, sizeof(leaf)) < 0 || !parent) {
        return -1;
    }
    if (!S_ISDIR(parent->mode) || !parent->i_ops || !parent->i_ops->symlink) {
        vfs_inode_put(parent);
        return -1;
    }

    int rc = parent->i_ops->symlink(parent, leaf, target);
    vfs_inode_put(parent);
    return rc < 0 ? -1 : 0;
}

ssize_t vfs_readlink(const char *path, char *buf, size_t size)
{
    inode_t *inode = NULL;
    if (vfs_lookup(path, &inode) < 0 || !inode) {
        return -1;
    }
    if (!inode->i_ops || !inode->i_ops->readlink) {
        vfs_inode_put(inode);
        return -1;
    }
    ssize_t rc = inode->i_ops->readlink(inode, buf, size);
    vfs_inode_put(inode);
    return rc;
}

int vfs_unlink(const char *path)
{
    inode_t *parent = NULL;
    char leaf[VFS_NAME_MAX + 1];
    if (vfs_lookup_parent(path, &parent, leaf, sizeof(leaf)) < 0 || !parent) {
        return -1;
    }
    if (!S_ISDIR(parent->mode) || !parent->i_ops || !parent->i_ops->unlink) {
        vfs_inode_put(parent);
        return -1;
    }
    int rc = parent->i_ops->unlink(parent, leaf);
    vfs_inode_put(parent);
    return rc < 0 ? -1 : 0;
}

int vfs_rmdir(const char *path)
{
    inode_t *parent = NULL;
    char leaf[VFS_NAME_MAX + 1];
    if (vfs_lookup_parent(path, &parent, leaf, sizeof(leaf)) < 0 || !parent) {
        return -1;
    }
    if (!S_ISDIR(parent->mode) || !parent->i_ops || !parent->i_ops->rmdir) {
        vfs_inode_put(parent);
        return -1;
    }
    int rc = parent->i_ops->rmdir(parent, leaf);
    vfs_inode_put(parent);
    return rc < 0 ? -1 : 0;
}

int vfs_rename(const char *old_path, const char *new_path)
{
    inode_t *old_dir = NULL;
    inode_t *new_dir = NULL;
    char old_leaf[VFS_NAME_MAX + 1];
    char new_leaf[VFS_NAME_MAX + 1];

    if (vfs_lookup_parent(old_path, &old_dir, old_leaf, sizeof(old_leaf)) < 0 || !old_dir) {
        return -1;
    }
    if (vfs_lookup_parent(new_path, &new_dir, new_leaf, sizeof(new_leaf)) < 0 || !new_dir) {
        vfs_inode_put(old_dir);
        return -1;
    }

    int rc = -1;
    if (old_dir->sb == new_dir->sb && old_dir->i_ops && old_dir->i_ops->rename) {
        rc = old_dir->i_ops->rename(old_dir, old_leaf, new_dir, new_leaf);
    }

    vfs_inode_put(new_dir);
    vfs_inode_put(old_dir);
    return rc < 0 ? -1 : 0;
}

int vfs_truncate(const char *path, uint64_t new_size)
{
    inode_t *inode = NULL;
    if (vfs_lookup(path, &inode) < 0 || !inode) {
        return -1;
    }
    int rc = -1;
    if (inode->i_ops && inode->i_ops->truncate) {
        rc = inode->i_ops->truncate(inode, new_size);
    }
    vfs_inode_put(inode);
    return rc < 0 ? -1 : 0;
}

int vfs_setattr(const char *path, const iattr_t *attr)
{
    if (!attr) {
        return -1;
    }
    inode_t *inode = NULL;
    if (vfs_lookup(path, &inode) < 0 || !inode) {
        return -1;
    }
    int rc = -1;
    if (inode->i_ops && inode->i_ops->setattr) {
        rc = inode->i_ops->setattr(inode, attr);
    }
    vfs_inode_put(inode);
    return rc < 0 ? -1 : 0;
}

int vfs_statfs(const char *path, statvfs_t *buf)
{
    if (!buf) {
        return -1;
    }
    vfs_mount_t *mnt = vfs_resolve_mount(path, NULL);
    if (!mnt || !mnt->sb || !mnt->sb->s_ops || !mnt->sb->s_ops->statfs) {
        return -1;
    }
    return mnt->sb->s_ops->statfs(mnt->sb, buf);
}

int vfs_sync(int wait)
{
    mutex_lock(&vfs_mount_lock);
    for (vfs_mount_t *cur = vfs_mounts; cur != NULL; cur = cur->next) {
        if (cur->sb && cur->sb->s_ops && cur->sb->s_ops->sync_fs) {
            cur->sb->s_ops->sync_fs(cur->sb, wait);
        }
    }
    mutex_unlock(&vfs_mount_lock);
    return 0;
}

static int vfs_print_dirent(const char *name, uint64_t ino, uint32_t mode, void *ctx)
{
    (void)ctx;
    char kind = S_ISDIR(mode) ? 'd' : (S_ISLNK(mode) ? 'l' : (S_ISCHR(mode) ? 'c' : '-'));
    kprintf(INFO, "  %c  ino=%llu  %s\n", kind, (unsigned long long)ino, name);
    return 0;
}

int vfs_list(const char *path)
{
    if (!path || path[0] != '/') {
        return -1;
    }

    inode_t *dir = NULL;
    if (vfs_lookup(path, &dir) < 0 || !dir) {
        return -1;
    }

    if (!S_ISDIR(dir->mode) || !dir->i_ops || !dir->i_ops->readdir) {
        vfs_inode_put(dir);
        return -1;
    }

    kprintf(INFO, "%s:\n", path);
    int rc = dir->i_ops->readdir(dir, vfs_print_dirent, NULL);
    vfs_inode_put(dir);
    return rc < 0 ? -1 : 0;
}

ssize_t vfs_readdir(file_t *file, vfs_dirent_cb_t cb, void *ctx)
{
    if (!file || !file->inode || !cb) {
        return -1;
    }
    if (!S_ISDIR(file->inode->mode)) {
        return -1;
    }
    if (!file->inode->i_ops || !file->inode->i_ops->readdir) {
        return -1;
    }
    return file->inode->i_ops->readdir(file->inode, cb, ctx);
}