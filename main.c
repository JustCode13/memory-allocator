#define _DEFAULT_SOURCE

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "memall.h"

void *current_mem = NULL;
void *mem_start = NULL;

size_t current_mem_size = 0;
size_t memory_size = 0;

size_t aligned_header_size = 0;
size_t aligned_footer_size = 0;

void combine_block(void);

void *find_mem_block(size_t req_size);

static size_t align_size(size_t size) { return (size + 15) & ~(size_t)15; }

static uintptr_t align_address(uintptr_t address, size_t alignment) {
    uintptr_t remainder = address % alignment;

    if (remainder == 0)
        return address;

    return address + (alignment - remainder);
}

/* Split a free block when enough space remains */
static void split_block(Header *header, size_t req_size) {

    size_t old_size = header->size;

    size_t metadata_size = aligned_header_size + aligned_footer_size;

    // Minimum remaining payload: 16 bytes
    if (old_size < req_size || old_size - req_size < metadata_size + 16) {

        header->status = 1;
        return;
    }

    Header *old_next = header->next;

    // Update original block
    header->size = req_size;
    header->status = 1;

    Footer *footer =
        (Footer *)((char *)header + aligned_header_size + req_size);

    footer->size = req_size;

    // Create new free block
    Header *new_header = (Header *)((char *)footer + aligned_footer_size);

    new_header->size = old_size - req_size - metadata_size;
    new_header->status = 0;
    new_header->next = old_next;

    // Create new footer
    Footer *new_footer =
        (Footer *)((char *)new_header + aligned_header_size + new_header->size);

    new_footer->size = new_header->size;

    // Update original block's next pointer
    header->next = new_header;
}

void *use_sbrk(size_t size) {

    if (size > INTPTR_MAX)
        return NULL;

    void *mem = sbrk((intptr_t)size);

    if (mem == (void *)-1) {
        printf("Error allocating memory with sbrk\n");
        return NULL;
    }

    return mem;
}

static int initialize_heap(void) {

    aligned_header_size = align_size(sizeof(Header));
    aligned_footer_size = align_size(sizeof(Footer));

    current_mem = use_sbrk(DEFAULT_MEM_SIZE);
    mem_start = current_mem;

    if (current_mem == NULL)
        return -1;

    current_mem_size = DEFAULT_MEM_SIZE;
    memory_size = DEFAULT_MEM_SIZE;

    printf("Memory start: %p\n", current_mem);

    return 0;
}

static int expand_heap(size_t required_size) {

    size_t growth = DEFAULT_MEM_SIZE;

    while (growth < required_size) {

        if (growth > SIZE_MAX - DEFAULT_MEM_SIZE)
            return -1;

        growth += DEFAULT_MEM_SIZE;
    }

    void *new_mem = use_sbrk(growth);

    if (new_mem == NULL)
        return -1;

    current_mem_size += growth;
    memory_size += growth;

    printf("Heap expanded by: %zu bytes\n", growth);

    return 0;
}

/* Main allocation function */
void *memall(size_t size) {

    if (size == 0)
        return NULL;

    if (size > SIZE_MAX - 15)
        return NULL;

    size_t aligned_size = align_size(size);

    // Calculate total allocation size safely
    if (aligned_size > SIZE_MAX - aligned_header_size)
        return NULL;

    size_t total_size = aligned_size + aligned_header_size;

    if (total_size > SIZE_MAX - aligned_footer_size)
        return NULL;

    total_size += aligned_footer_size;

    /*
     * STEP 1: Search previously freed blocks
     */

    combine_block();

    void *found_mem_block = find_mem_block(aligned_size);

    if (found_mem_block != NULL) {

        Header *header =
            (Header *)((char *)found_mem_block - aligned_header_size);

        split_block(header, aligned_size);

        return found_mem_block;
    }

    /*
     * STEP 2: Allocate from unused heap memory
     */

    uintptr_t start = align_address((uintptr_t)current_mem, 16);

    size_t address_padding = start - (uintptr_t)current_mem;

    if (address_padding > SIZE_MAX - total_size)
        return NULL;

    size_t required = total_size + address_padding;

    /*
     * STEP 3: Expand heap if necessary
     */

    if (required > current_mem_size) {

        size_t required_growth = required - current_mem_size;

        if (expand_heap(required_growth) != 0)
            return NULL;
    }

    /*
     * STEP 4: Update remaining capacity
     */

    current_mem_size -= required;

    /*
     * STEP 5: Initialize header
     */

    Header *header = (Header *)start;

    header->size = aligned_size;
    header->status = 1;

    header->next = (Header *)((char *)start + total_size);

    /*
     * STEP 6: Return user memory
     */

    void *mem = (char *)start + aligned_header_size;

    /*
     * STEP 7: Initialize footer
     */

    Footer *footer = (Footer *)((char *)mem + aligned_size);

    footer->size = aligned_size;

    /*
     * STEP 8: Advance allocation pointer
     */

    current_mem = (char *)start + total_size;

    return mem;
}

void freemem(void *mem) {
    if (mem == NULL) {
        return;
    }

    Header *header = (Header *)((char *)mem - align_size(sizeof(Header)));

    size_t size = header->size;

    memset(mem, 0, size);

    header->status = 0;
}

void *memreal(void *mem, size_t size) {

    void *new_mem;

    if ((new_mem = memall(size)) == NULL) {
        return NULL;
    }

    Header *header = (Header *)((char *)mem - align_size(sizeof(Header)));

    size_t old_size = header->size;

    memcpy(new_mem, mem, old_size);

    return new_mem;
}

size_t get_mem_size(void *mem) {
    Header *header = (Header *)((char *)mem - align_size(sizeof(Header)));

    size_t size = header->size;

    return size;
}

// 0 1
// 0 0

void combine_block(void) {

    Header *header = (Header *)align_address((uintptr_t)mem_start, 16);

    while ((char *)header + aligned_header_size <= (char *)current_mem) {

        // Validate current block size
        if (header->size >
            (size_t)((char *)current_mem - (char *)header -
                     aligned_header_size - aligned_footer_size)) {
            break;
        }

        // Calculate current footer
        Footer *footer =
            (Footer *)((char *)header + aligned_header_size + header->size);

        // Calculate next header
        Header *next_header = (Header *)((char *)footer + aligned_footer_size);

        // Check if next header is within heap bounds
        if ((char *)next_header + aligned_header_size > (char *)current_mem) {
            break;
        }

        // Validate next block size
        if (next_header->size >
            (size_t)((char *)current_mem - (char *)next_header -
                     aligned_header_size - aligned_footer_size)) {
            break;
        }

        // Both blocks must be free
        if (header->status == 0 && next_header->status == 0) {

            // Calculate merged payload size
            size_t merged_size = header->size + aligned_footer_size +
                                 aligned_header_size + next_header->size;

            // Update current header
            header->size = merged_size;

            // Calculate merged footer
            Footer *merged_footer =
                (Footer *)((char *)header + aligned_header_size + merged_size);

            merged_footer->size = merged_size;

            // Update next pointer
            header->next =
                (Header *)((char *)merged_footer + aligned_footer_size);

            // Do not advance header.
            // Attempt to merge with the next block again.
        } else {

            // Move to next block
            header = next_header;
        }
    }
}

/* Find a suitable free block */
void *find_mem_block(size_t req_size) {

    Header *header = (Header *)align_address((uintptr_t)mem_start, 16);

    while ((char *)header + aligned_header_size <= (char *)current_mem) {

        if (header->size >
            (size_t)((char *)current_mem - (char *)header -
                     aligned_header_size - aligned_footer_size)) {
            break;
        }

        if (header->status == 0 && header->size >= req_size) {
            return (char *)header + aligned_header_size;
        }

        Header *next_header = (Header *)((char *)header + aligned_header_size +
                                         header->size + aligned_footer_size);

        if ((char *)next_header <= (char *)header)
            break;

        header = next_header;
    }

    return NULL;
}

int main(void) {

    if (initialize_heap() != 0)
        return -1;

    char *name = memall(100);

    if (name == NULL)
        return -1;

    strcpy(name, "tanmaya");

    printf("address %p\n", (void *)name);
    printf("name %s\n", name);

    printf("size: %zu\n", get_mem_size(name));

    char *new_mem = memreal(name, 200);

    printf("name after free: %s\n", name);
    printf("size: %zu\n", get_mem_size(new_mem));
    printf("address %p\n", (void *)new_mem);

    return 0;
}
