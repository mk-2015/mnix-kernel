#pragma once

#include <common.h>
#include <stddef.h>

struct blk_dev;

typedef struct blk_ops {
    int (*read_blocks)(struct blk_dev *dev, uint64_t lba, uint64_t count, void *buf);
    int (*write_blocks)(struct blk_dev *dev, uint64_t lba, uint64_t count, const void *buf);
    int (*flush)(struct blk_dev *dev);
} blk_ops_t;

typedef struct blk_dev {
    const char      *name;
    uint32_t         block_size;   /* e.g. 512 or 4096 */
    uint64_t         block_count;  /* total blocks on device */
    const blk_ops_t *ops;
    void            *priv;         /* driver-private state (e.g. ramdisk base ptr) */
} blk_dev_t;

int  blk_register(blk_dev_t *dev);
int  blk_read(blk_dev_t *dev, uint64_t lba, uint64_t count, void *buf);
int  blk_write(blk_dev_t *dev, uint64_t lba, uint64_t count, const void *buf);
int  blk_flush(blk_dev_t *dev);