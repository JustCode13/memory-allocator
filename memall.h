#ifndef MEMALL_H
#define MEMALL_H

#include <stddef.h>

#define DEFAULT_MEM_SIZE 4096

typedef struct Header {
    int status; // status 1 means not free and 0 means free
    size_t size;
    struct Header *next;
} Header;

typedef struct Footer {
    size_t size;
} Footer;

#endif
