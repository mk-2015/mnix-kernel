#pragma once

/* Internal Kernel Errors */

#define NONE       0
#define EINVAL     1
#define ENOMEM     2
#define EBUSY      3
#define EEXIST     4
#define EIMPL      5
#define EFAULT     6
#define EAGAIN     7
#define EACCESS    8 /* Permission Denied in the kernel? */
#define EIO        9
#define EOVERFLOW  10