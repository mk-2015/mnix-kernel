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
    uint32_t        kind;          /* S_IFDIR or S_IFREG */
    mutex_t         lock;          /* Protects directory entries or file blocks */

    /* Used when kind == S_IFDIR */
    ramfs_dirent_t *entries;

    /* Used when kind == S_IFREG: dynamic array of RAMFS_BLOCK_SIZE chunks */
    uint8_t       **blocks;
    size_t          block_cap;
    size_t          block_count;
} ramfs_node_t;

typedef struct ramfs_sb_info {
    uint64_t next_ino;
    mutex_t  ino_lock;
} ramfs_sb_info_t;

/* Forward declarations for ops defined in fs/ramfs/fs.c */
extern const inode_ops_t ramfs_dir_inode_ops;
extern const inode_ops_t ramfs_reg_inode_ops;
extern const file_ops_t  ramfs_dir_file_ops;
extern const file_ops_t  ramfs_reg_file_ops;

static uint64_t ramfs_alloc_ino(superblock_t *sb)
{
    ramfs_sb_info_t *info = (ramfs_sb_info_t *)sb->fs_private;
    if (!info) {
        return 1;
    }
    mutex_lock(&info->ino_lock);
    uint64_t ino = info->next_ino++;
    mutex_unlock(&info->ino_lock);
    return ino;
}

inode_t *ramfs_alloc_inode_with_mode(superblock_t *sb, uint32_t mode)
{
    if (!sb) {
        return NULL;
    }

    inode_t *inode = (inode_t *)kmalloc(sizeof(inode_t));
    if (!inode) {
        return NULL;
    }

    ramfs_node_t *node = (ramfs_node_t *)kmalloc(sizeof(ramfs_node_t));
    if (!node) {
        kfree(inode);
        return NULL;
    }

    k_memset(inode, 0, sizeof(*inode));
    k_memset(node, 0, sizeof(*node));

    mutex_init(&inode->lock);
    mutex_init(&node->lock);

    uint32_t ftype = mode & S_IFMT;
    if (ftype == 0) {
        ftype = S_IFREG;
    }

    inode->ino = ramfs_alloc_ino(sb);
    inode->mode = ftype | (mode & 0777u);
    inode->nlink = S_ISDIR(inode->mode) ? 2u : 1u;
    inode->size = 0;
    inode->blocks = 0;
    inode->dev = sb->dev;
    inode->rdev = 0;
    inode->refcount = 1;
    inode->flags = 0;
    inode->sb = sb;
    inode->fpv = node;

    node->kind = ftype;

    if (S_ISDIR(inode->mode)) {
        inode->i_ops = &ramfs_dir_inode_ops;
        inode->f_ops = &ramfs_dir_file_ops;
    } else {
        inode->i_ops = &ramfs_reg_inode_ops;
        inode->f_ops = &ramfs_reg_file_ops;
    }

    return inode;
}

static inode_t *ramfs_s_alloc_inode(superblock_t *sb)
{
    return ramfs_alloc_inode_with_mode(sb, S_IFREG | 0644u);
}

void ramfs_free_file_blocks(ramfs_node_t *node, size_t keep_blocks)
{
    if (!node || !node->blocks) {
        return;
    }
    for (size_t i = keep_blocks; i < node->block_count; i++) {
        if (node->blocks[i]) {
            kfree(node->blocks[i]);
            node->blocks[i] = NULL;
        }
    }
    node->block_count = keep_blocks;
}

int ramfs_ensure_file_blocks(ramfs_node_t *node, size_t needed_blocks)
{
    if (!node) {
        return -1;
    }
    if (needed_blocks <= node->block_cap) {
        if (needed_blocks > node->block_count) {
            for (size_t i = node->block_count; i < needed_blocks; i++) {
                if (!node->blocks[i]) {
                    node->blocks[i] = (uint8_t *)kmalloc(RAMFS_BLOCK_SIZE);
                    if (!node->blocks[i]) {
                        return -1;
                    }
                    k_memset(node->blocks[i], 0, RAMFS_BLOCK_SIZE);
                }
            }
            node->block_count = needed_blocks;
        }
        return 0;
    }

    size_t new_cap = node->block_cap ? node->block_cap * 2 : 8;
    while (new_cap < needed_blocks) {
        new_cap *= 2;
    }

    uint8_t **new_blocks = (uint8_t **)kmalloc(sizeof(uint8_t *) * new_cap);
    if (!new_blocks) {
        return -1;
    }
    k_memset(new_blocks, 0, sizeof(uint8_t *) * new_cap);

    if (node->blocks && node->block_cap > 0) {
        k_memcpy(new_blocks, node->blocks, sizeof(uint8_t *) * node->block_cap);
        kfree(node->blocks);
    }

    node->blocks = new_blocks;
    node->block_cap = new_cap;

    for (size_t i = node->block_count; i < needed_blocks; i++) {
        node->blocks[i] = (uint8_t *)kmalloc(RAMFS_BLOCK_SIZE);
        if (!node->blocks[i]) {
            return -1;
        }
        k_memset(node->blocks[i], 0, RAMFS_BLOCK_SIZE);
    }
    node->block_count = needed_blocks;
    return 0;
}

static void ramfs_s_destroy_inode(inode_t *inode)
{
    if (!inode) {
        return;
    }

    if (inode->flags & VFS_I_STATIC) {
        return;
    }

    ramfs_node_t *node = (ramfs_node_t *)inode->fpv;
    if (node) {
        if (S_ISDIR(inode->mode)) {
            ramfs_dirent_t *cur = node->entries;
            while (cur) {
                ramfs_dirent_t *next = cur->next;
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
                    if (rem_refs == 0) {
                        ramfs_s_destroy_inode(cur->inode);
                    }
                }
                kfree(cur);
                cur = next;
            }
        } else {
            ramfs_free_file_blocks(node, 0);
            if (node->blocks) {
                kfree(node->blocks);
            }
        }
        kfree(node);
    }

    kfree(inode);
}

static int ramfs_s_statfs(superblock_t *sb, statvfs_t *buf)
{
    if (!sb || !buf) {
        return -1;
    }
    k_memset(buf, 0, sizeof(*buf));
    buf->f_bsize = RAMFS_BLOCK_SIZE;
    buf->f_frsize = RAMFS_BLOCK_SIZE;
    buf->f_namemax = RAMFS_NAME_MAX;
    return 0;
}

static void ramfs_s_put_super(superblock_t *sb)
{
    if (!sb) {
        return;
    }
    if (sb->root) {
        ramfs_s_destroy_inode(sb->root);
        sb->root = NULL;
    }
    if (sb->fs_private) {
        kfree(sb->fs_private);
        sb->fs_private = NULL;
    }
    kfree(sb);
}

static const superblock_ops_t ramfs_super_ops = {
    .alloc_inode   = ramfs_s_alloc_inode,
    .destroy_inode = ramfs_s_destroy_inode,
    .write_inode   = NULL,
    .sync_fs       = NULL,
    .statfs        = ramfs_s_statfs,
    .put_super     = ramfs_s_put_super,
};

superblock_t *ramfs_sb_create(filesystem_type_t *fs_type, uint32_t flags)
{
    superblock_t *sb = (superblock_t *)kmalloc(sizeof(superblock_t));
    if (!sb) {
        return NULL;
    }

    ramfs_sb_info_t *info = (ramfs_sb_info_t *)kmalloc(sizeof(ramfs_sb_info_t));
    if (!info) {
        kfree(sb);
        return NULL;
    }

    k_memset(sb, 0, sizeof(*sb));
    k_memset(info, 0, sizeof(*info));

    mutex_init(&sb->lock);
    mutex_init(&info->ino_lock);
    info->next_ino = 2;

    sb->block_size = RAMFS_BLOCK_SIZE;
    sb->block_size_bits = 12;
    sb->magic = 0x52414d46u; /* "RAMF" */
    sb->flags = flags;
    sb->max_file_size = (uint64_t)-1;
    sb->dev = 1;
    sb->refcount = 1;
    sb->type = fs_type;
    sb->s_ops = &ramfs_super_ops;
    sb->fs_private = info;

    sb->root = ramfs_alloc_inode_with_mode(sb, S_IFDIR | 0755u);
    if (!sb->root) {
        kfree(info);
        kfree(sb);
        return NULL;
    }
    sb->root->ino = 1;

    return sb;
}