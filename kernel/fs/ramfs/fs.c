#include <fs/vfs.h>
#include <sync/mutex.h>
#include <util.h>
#include <mm/heap.h>

#define RAMFS_BLOCK_SIZE 4096u
#define RAMFS_NAME_MAX   255u

typedef struct ramfs_dirent {
    char                name[RAMFS_NAME_MAX + 1];
    inode_t            *inode;
    struct ramfs_dirent *next;
} ramfs_dirent_t;

typedef struct ramfs_node {
    uint32_t        kind;
    mutex_t         lock;
    ramfs_dirent_t *entries;
    uint8_t       **blocks;
    size_t          block_cap;
    size_t          block_count;
} ramfs_node_t;

/* From fs/ramfs/mem.c */
extern superblock_t *ramfs_sb_create(filesystem_type_t *fs_type, uint32_t flags);
extern inode_t      *ramfs_alloc_inode_with_mode(superblock_t *sb, uint32_t mode);
extern void          ramfs_free_file_blocks(ramfs_node_t *node, size_t keep_blocks);
extern int           ramfs_ensure_file_blocks(ramfs_node_t *node, size_t needed_blocks);

static ramfs_dirent_t *ramfs_find_entry_unlocked(ramfs_node_t *dir_node, const char *name)
{
    for (ramfs_dirent_t *d = dir_node->entries; d != NULL; d = d->next) {
        if (k_strcmp(d->name, name) == 0) {
            return d;
        }
    }
    return NULL;
}

static int ramfs_add_entry(inode_t *dir, const char *name, uint32_t mode, inode_t **out_inode)
{
    if (!dir || !name || name[0] == '\0') {
        return -1;
    }
    if (k_strlen(name) > RAMFS_NAME_MAX) {
        return -1;
    }
    if (k_strcmp(name, ".") == 0 || k_strcmp(name, "..") == 0) {
        return -1;
    }

    ramfs_node_t *dir_node = (ramfs_node_t *)dir->fpv;
    if (!dir_node || !S_ISDIR(dir->mode)) {
        return -1;
    }

    mutex_lock(&dir_node->lock);
    if (ramfs_find_entry_unlocked(dir_node, name) != NULL) {
        mutex_unlock(&dir_node->lock);
        return -1; /* Already exists */
    }

    inode_t *child = ramfs_alloc_inode_with_mode(dir->sb, mode);
    if (!child) {
        mutex_unlock(&dir_node->lock);
        return -1;
    }

    ramfs_dirent_t *ent = (ramfs_dirent_t *)kmalloc(sizeof(ramfs_dirent_t));
    if (!ent) {
        mutex_unlock(&dir_node->lock);
        if (dir->sb && dir->sb->s_ops && dir->sb->s_ops->destroy_inode) {
            dir->sb->s_ops->destroy_inode(child);
        }
        return -1;
    }

    k_memset(ent, 0, sizeof(*ent));
    k_memcpy(ent->name, name, k_strlen(name) + 1);
    ent->inode = child;

    /* Directory entry holds one reference to child inode */
    mutex_lock(&child->lock);
    child->refcount++;
    mutex_unlock(&child->lock);

    ent->next = dir_node->entries;
    dir_node->entries = ent;

    if (S_ISDIR(mode)) {
        mutex_lock(&dir->lock);
        dir->nlink++;
        mutex_unlock(&dir->lock);
    }

    mutex_unlock(&dir_node->lock);

    if (out_inode) {
        mutex_lock(&child->lock);
        child->refcount++;
        mutex_unlock(&child->lock);
        *out_inode = child;
    }

    return 0;
}

static int ramfs_i_lookup(inode_t *dir, const char *name, inode_t **res)
{
    if (!dir || !name || !res) {
        return -1;
    }

    if (k_strcmp(name, ".") == 0) {
        mutex_lock(&dir->lock);
        dir->refcount++;
        mutex_unlock(&dir->lock);
        *res = dir;
        return 0;
    }

    ramfs_node_t *dir_node = (ramfs_node_t *)dir->fpv;
    if (!dir_node || !S_ISDIR(dir->mode)) {
        return -1;
    }

    mutex_lock(&dir_node->lock);
    ramfs_dirent_t *ent = ramfs_find_entry_unlocked(dir_node, name);
    if (!ent || !ent->inode) {
        mutex_unlock(&dir_node->lock);
        return -1;
    }

    inode_t *found = ent->inode;
    mutex_lock(&found->lock);
    found->refcount++;
    mutex_unlock(&found->lock);
    mutex_unlock(&dir_node->lock);

    *res = found;
    return 0;
}

static int ramfs_i_create(inode_t *dir, const char *name, uint32_t mode, inode_t **res)
{
    uint32_t reg_mode = S_IFREG | (mode & 0777u);
    return ramfs_add_entry(dir, name, reg_mode, res);
}

static int ramfs_i_mkdir(inode_t *dir, const char *name, uint32_t mode, inode_t **res)
{
    uint32_t dir_mode = S_IFDIR | (mode & 0777u);
    return ramfs_add_entry(dir, name, dir_mode, res);
}

static int ramfs_i_unlink(inode_t *dir, const char *name)
{
    if (!dir || !name || name[0] == '\0') {
        return -1;
    }
    ramfs_node_t *dir_node = (ramfs_node_t *)dir->fpv;
    if (!dir_node || !S_ISDIR(dir->mode)) {
        return -1;
    }

    mutex_lock(&dir_node->lock);
    ramfs_dirent_t *prev = NULL;
    ramfs_dirent_t *cur = dir_node->entries;
    while (cur) {
        if (k_strcmp(cur->name, name) == 0) {
            if (cur->inode && S_ISDIR(cur->inode->mode)) {
                mutex_unlock(&dir_node->lock);
                return -1; /* Use rmdir for directories */
            }
            if (prev) {
                prev->next = cur->next;
            } else {
                dir_node->entries = cur->next;
            }
            mutex_unlock(&dir_node->lock);

            if (cur->inode) {
                mutex_lock(&cur->inode->lock);
                if (cur->inode->nlink > 0) {
                    cur->inode->nlink--;
                }
                if (cur->inode->refcount > 0) {
                    cur->inode->refcount--;
                }
                uint32_t rem_refs = cur->inode->refcount;
                mutex_unlock(&cur->inode->lock);

                if (rem_refs == 0 && dir->sb && dir->sb->s_ops && dir->sb->s_ops->destroy_inode) {
                    dir->sb->s_ops->destroy_inode(cur->inode);
                }
            }

            kfree(cur);
            return 0;
        }
        prev = cur;
        cur = cur->next;
    }

    mutex_unlock(&dir_node->lock);
    return -1;
}

static int ramfs_i_rmdir(inode_t *dir, const char *name)
{
    if (!dir || !name || name[0] == '\0') {
        return -1;
    }
    ramfs_node_t *dir_node = (ramfs_node_t *)dir->fpv;
    if (!dir_node || !S_ISDIR(dir->mode)) {
        return -1;
    }

    mutex_lock(&dir_node->lock);
    ramfs_dirent_t *prev = NULL;
    ramfs_dirent_t *cur = dir_node->entries;
    while (cur) {
        if (k_strcmp(cur->name, name) == 0) {
            inode_t *target = cur->inode;
            if (!target || !S_ISDIR(target->mode)) {
                mutex_unlock(&dir_node->lock);
                return -1;
            }

            ramfs_node_t *target_node = (ramfs_node_t *)target->fpv;
            mutex_lock(&target_node->lock);
            if (target_node->entries != NULL) {
                mutex_unlock(&target_node->lock);
                mutex_unlock(&dir_node->lock);
                return -1; /* Directory not empty */
            }
            mutex_unlock(&target_node->lock);

            if (prev) {
                prev->next = cur->next;
            } else {
                dir_node->entries = cur->next;
            }
            mutex_unlock(&dir_node->lock);

            mutex_lock(&dir->lock);
            if (dir->nlink > 2) {
                dir->nlink--;
            }
            mutex_unlock(&dir->lock);

            mutex_lock(&target->lock);
            target->nlink = 0;
            if (target->refcount > 0) {
                target->refcount--;
            }
            uint32_t rem_refs = target->refcount;
            mutex_unlock(&target->lock);

            if (rem_refs == 0 && dir->sb && dir->sb->s_ops && dir->sb->s_ops->destroy_inode) {
                dir->sb->s_ops->destroy_inode(target);
            }

            kfree(cur);
            return 0;
        }
        prev = cur;
        cur = cur->next;
    }

    mutex_unlock(&dir_node->lock);
    return -1;
}

static int ramfs_i_truncate(inode_t *inode, uint64_t new_size)
{
    if (!inode || !S_ISREG(inode->mode)) {
        return -1;
    }
    ramfs_node_t *node = (ramfs_node_t *)inode->fpv;
    if (!node) {
        return -1;
    }

    mutex_lock(&node->lock);
    size_t needed_blocks = (size_t)((new_size + RAMFS_BLOCK_SIZE - 1) / RAMFS_BLOCK_SIZE);
    if (needed_blocks < node->block_count) {
        ramfs_free_file_blocks(node, needed_blocks);
    } else if (needed_blocks > node->block_count) {
        if (ramfs_ensure_file_blocks(node, needed_blocks) < 0) {
            mutex_unlock(&node->lock);
            return -1;
        }
    }
    mutex_unlock(&node->lock);

    mutex_lock(&inode->lock);
    inode->size = new_size;
    inode->blocks = needed_blocks;
    mutex_unlock(&inode->lock);
    return 0;
}

static int ramfs_i_setattr(inode_t *inode, const iattr_t *attr)
{
    if (!inode || !attr) {
        return -1;
    }
    if (attr->valid & ATTR_SIZE) {
        if (ramfs_i_truncate(inode, attr->size) < 0) {
            return -1;
        }
    }
    mutex_lock(&inode->lock);
    if (attr->valid & ATTR_MODE) {
        inode->mode = (inode->mode & S_IFMT) | (attr->mode & 0777u);
    }
    if (attr->valid & ATTR_UID) {
        inode->uid = attr->uid;
    }
    if (attr->valid & ATTR_GID) {
        inode->gid = attr->gid;
    }
    if (attr->valid & ATTR_ATIME) {
        inode->atime = attr->atime;
    }
    if (attr->valid & ATTR_MTIME) {
        inode->mtime = attr->mtime;
    }
    if (attr->valid & ATTR_CTIME) {
        inode->ctime = attr->ctime;
    }
    mutex_unlock(&inode->lock);
    return 0;
}

static ssize_t ramfs_f_read(file_t *file, void *buf, size_t count)
{
    if (!file || !file->inode || !buf) {
        return -1;
    }
    if (count == 0) {
        return 0;
    }

    inode_t *inode = file->inode;
    ramfs_node_t *node = (ramfs_node_t *)inode->fpv;
    if (!node || !S_ISREG(inode->mode)) {
        return -1;
    }

    mutex_lock(&file->lock);
    uint64_t pos = file->pos;
    mutex_unlock(&file->lock);

    mutex_lock(&inode->lock);
    uint64_t file_size = inode->size;
    mutex_unlock(&inode->lock);

    if (pos >= file_size) {
        return 0; /* EOF */
    }

    uint64_t avail = file_size - pos;
    size_t to_read = (count < avail) ? count : (size_t)avail;
    size_t done = 0;

    mutex_lock(&node->lock);
    while (done < to_read) {
        uint64_t cur_pos = pos + done;
        size_t blk_idx = (size_t)(cur_pos / RAMFS_BLOCK_SIZE);
        size_t blk_off = (size_t)(cur_pos % RAMFS_BLOCK_SIZE);
        size_t chunk = RAMFS_BLOCK_SIZE - blk_off;
        if (chunk > (to_read - done)) {
            chunk = to_read - done;
        }

        if (blk_idx < node->block_count && node->blocks[blk_idx]) {
            k_memcpy((uint8_t *)buf + done, node->blocks[blk_idx] + blk_off, chunk);
        } else {
            k_memset((uint8_t *)buf + done, 0, chunk);
        }

        done += chunk;
    }
    mutex_unlock(&node->lock);

    mutex_lock(&file->lock);
    file->pos = pos + done;
    mutex_unlock(&file->lock);

    return (ssize_t)done;
}

static ssize_t ramfs_f_write(file_t *file, const void *buf, size_t count)
{
    if (!file || !file->inode || !buf) {
        return -1;
    }
    if (count == 0) {
        return 0;
    }

    inode_t *inode = file->inode;
    ramfs_node_t *node = (ramfs_node_t *)inode->fpv;
    if (!node || !S_ISREG(inode->mode)) {
        return -1;
    }

    mutex_lock(&file->lock);
    uint64_t pos = file->pos;
    mutex_unlock(&file->lock);

    uint64_t end_pos = pos + (uint64_t)count;
    size_t needed_blocks = (size_t)((end_pos + RAMFS_BLOCK_SIZE - 1) / RAMFS_BLOCK_SIZE);

    mutex_lock(&node->lock);
    if (ramfs_ensure_file_blocks(node, needed_blocks) < 0) {
        mutex_unlock(&node->lock);
        return -1;
    }

    size_t done = 0;
    while (done < count) {
        uint64_t cur_pos = pos + done;
        size_t blk_idx = (size_t)(cur_pos / RAMFS_BLOCK_SIZE);
        size_t blk_off = (size_t)(cur_pos % RAMFS_BLOCK_SIZE);
        size_t chunk = RAMFS_BLOCK_SIZE - blk_off;
        if (chunk > (count - done)) {
            chunk = count - done;
        }

        k_memcpy(node->blocks[blk_idx] + blk_off, (const uint8_t *)buf + done, chunk);
        done += chunk;
    }
    mutex_unlock(&node->lock);

    mutex_lock(&inode->lock);
    if (end_pos > inode->size) {
        inode->size = end_pos;
    }
    inode->blocks = needed_blocks;
    mutex_unlock(&inode->lock);

    mutex_lock(&file->lock);
    file->pos = pos + done;
    mutex_unlock(&file->lock);

    return (ssize_t)done;
}

static int ramfs_i_readdir(inode_t *dir, vfs_dirent_cb_t cb, void *ctx)
{
    if (!dir || !cb || !S_ISDIR(dir->mode)) {
        return -1;
    }

    ramfs_node_t *dir_node = (ramfs_node_t *)dir->fpv;
    if (!dir_node) {
        return -1;
    }

    mutex_lock(&dir_node->lock);
    for (ramfs_dirent_t *d = dir_node->entries; d != NULL; d = d->next) {
        uint64_t ino = d->inode ? d->inode->ino : 0;
        uint32_t mode = d->inode ? d->inode->mode : 0;
        int rc = cb(d->name, ino, mode, ctx);
        if (rc != 0) {
            mutex_unlock(&dir_node->lock);
            return rc;
        }
    }
    mutex_unlock(&dir_node->lock);
    return 0;
}

const inode_ops_t ramfs_dir_inode_ops = {
    .lookup   = ramfs_i_lookup,
    .create   = ramfs_i_create,
    .mkdir    = ramfs_i_mkdir,
    .mknod    = NULL,
    .symlink  = NULL,
    .unlink   = ramfs_i_unlink,
    .rmdir    = ramfs_i_rmdir,
    .rename   = NULL,
    .readlink = NULL,
    .truncate = NULL,
    .setattr  = ramfs_i_setattr,
    .readdir = ramfs_i_readdir,
};

const inode_ops_t ramfs_reg_inode_ops = {
    .lookup   = NULL,
    .create   = NULL,
    .mkdir    = NULL,
    .mknod    = NULL,
    .symlink  = NULL,
    .unlink   = NULL,
    .rmdir    = NULL,
    .rename   = NULL,
    .readlink = NULL,
    .truncate = ramfs_i_truncate,
    .setattr  = ramfs_i_setattr,
};

const file_ops_t ramfs_dir_file_ops = {
    .open    = NULL,
    .release = NULL,
    .read    = NULL,
    .write   = NULL,
    .llseek  = NULL,
    .ioctl   = NULL,
};

const file_ops_t ramfs_reg_file_ops = {
    .open    = NULL,
    .release = NULL,
    .read    = ramfs_f_read,
    .write   = ramfs_f_write,
    .llseek  = NULL,
    .ioctl   = NULL,
};

static superblock_t *ramfs_mount(filesystem_type_t *fs_type,
                                   uint32_t flags,
                                   const char *dev_name,
                                   void *data)
{
    (void)dev_name;
    (void)data;
    return ramfs_sb_create(fs_type, flags);
}

static filesystem_type_t ramfs_type = {
    .name    = "ramfs",
    .flags   = FS_VIRTUAL | FS_NO_DEV,
    .mount   = ramfs_mount,
    .kill_sb = NULL,
};

static void ramfs_auto_register(void)
{
    vfs_register_fs(&ramfs_type);
}

VFS_REGISTER_FS_INIT(ramfs_auto_register);