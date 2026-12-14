#ifndef WTFG3_ANALOG_SOURCE_CONTRACT_H
#define WTFG3_ANALOG_SOURCE_CONTRACT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { WTFG3_LUT_CAPACITY = 13, WTFG3_PATCH_COUNT = 6, WTFG3_BUILD_ID_SIZE = 16 };

static bool wtfg3_has_build_id(const void *notes, size_t size,
                              const unsigned char expected[WTFG3_BUILD_ID_SIZE])
{
    const unsigned char *cursor = notes;
    bool matches = false;
    while (size >= 3 * sizeof(uint32_t)) {
        uint32_t header[3];
        memcpy(header, cursor, sizeof(header));
        cursor += sizeof(header);
        size -= sizeof(header);
        size_t name = ((size_t)header[0] + 3) & ~(size_t)3;
        size_t desc = ((size_t)header[1] + 3) & ~(size_t)3;
        if (name > size || desc > size - name)
            return false;
        if (header[2] == 3 && header[0] == 4 && !memcmp(cursor, "GNU", 4)) {
            if (matches || header[1] != WTFG3_BUILD_ID_SIZE ||
                memcmp(cursor + name, expected, WTFG3_BUILD_ID_SIZE))
                return false;
            matches = true;
        }
        cursor += name + desc;
        size -= name + desc;
    }
    return matches && size == 0;
}

static bool wtfg3_valid_stock_count(int count)
{
    return count >= 0 && count <= WTFG3_LUT_CAPACITY;
}

static bool wtfg3_stock_index(int count, int index)
{
    return wtfg3_valid_stock_count(count) && index >= 0 && index < count;
}

enum wtfg3_index_route { WTFG3_REJECT, WTFG3_STOCK, WTFG3_CUSTOM };

/* custom_index is the index this instance originally advertised, or -1. */
static enum wtfg3_index_route wtfg3_route_index(int count, int index, int custom_index)
{
    if (custom_index >= 0 && index == custom_index)
        return wtfg3_valid_stock_count(count) && index == count ? WTFG3_CUSTOM : WTFG3_REJECT;
    return wtfg3_stock_index(count, index) ? WTFG3_STOCK : WTFG3_REJECT;
}

static bool wtfg3_stock_commit(int count, int pending, int button)
{
    return (button == 0 || button == 1) && wtfg3_stock_index(count, pending);
}

struct wtfg3_patch {
    const char *name;
    uintptr_t *slot;
    uintptr_t original;
    uintptr_t replacement;
};

struct wtfg3_patch_page {
    uintptr_t address;
    bool writable;
};

struct wtfg3_patch_ops {
    bool (*protect)(uintptr_t page, bool writable, void *context);
    void (*event)(const char *step, const char *name, void *context);
    void *context;
};

static bool wtfg3_stock_slots(const struct wtfg3_patch patches[WTFG3_PATCH_COUNT],
                             const struct wtfg3_patch_ops *ops)
{
    for (size_t i = 0; i < WTFG3_PATCH_COUNT; ++i) {
        if (__atomic_load_n(patches[i].slot, __ATOMIC_ACQUIRE) != patches[i].original) {
            ops->event("slot-mismatch", patches[i].name, ops->context);
            return false;
        }
    }
    return true;
}

static bool wtfg3_swap_slot(const struct wtfg3_patch *patch, bool restore)
{
    uintptr_t expected = restore ? patch->replacement : patch->original;
    uintptr_t value = restore ? patch->original : patch->replacement;
    return __atomic_compare_exchange_n(patch->slot, &expected, value, false,
                                       __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

/* The caller verifies the ELF and page protections. Feature activation
 * happens only after this function restores every page to read-only. */
static bool wtfg3_install_slots(const struct wtfg3_patch patches[WTFG3_PATCH_COUNT],
                               const struct wtfg3_patch_ops *ops, size_t page_size)
{
    if (!wtfg3_stock_slots(patches, ops))
        return false;

    struct wtfg3_patch_page pages[WTFG3_PATCH_COUNT] = {0};
    size_t page_count = 0;
    size_t slot_page[WTFG3_PATCH_COUNT];
    size_t written = 0;
    for (size_t i = 0; i < WTFG3_PATCH_COUNT; ++i) {
        uintptr_t page = (uintptr_t)patches[i].slot & ~(uintptr_t)(page_size - 1);
        size_t j = 0;
        while (j < page_count && pages[j].address != page)
            ++j;
        if (j == page_count)
            pages[page_count++].address = page;
        slot_page[i] = j;
    }
    for (size_t i = 0; i < page_count; ++i) {
        if (!ops->protect(pages[i].address, true, ops->context))
            goto rollback;
        pages[i].writable = true;
    }
    if (!wtfg3_stock_slots(patches, ops))
        goto rollback;

    while (written < WTFG3_PATCH_COUNT) {
        const struct wtfg3_patch *patch = &patches[written];
        if (!wtfg3_swap_slot(patch, false)) {
            ops->event("cas-mismatch", patch->name, ops->context);
            goto rollback;
        }
        ++written;
        ops->event("slot-installed", patch->name, ops->context);
    }
    for (size_t i = 0; i < page_count; ++i) {
        if (!ops->protect(pages[i].address, false, ops->context))
            goto rollback;
        pages[i].writable = false;
    }
    return true;

rollback:
    while (written > 0) {
        const struct wtfg3_patch *patch = &patches[--written];
        struct wtfg3_patch_page *page = &pages[slot_page[written]];
        if (!page->writable)
            page->writable = ops->protect(page->address, true, ops->context);
        if (!page->writable) {
            ops->event("rollback-blocked", patch->name, ops->context);
        } else if (!wtfg3_swap_slot(patch, true)) {
            ops->event("rollback-slot-changed", patch->name, ops->context);
        } else {
            ops->event("slot-restored", patch->name, ops->context);
        }
    }
    for (size_t i = 0; i < page_count; ++i) {
        if (pages[i].writable && !ops->protect(pages[i].address, false, ops->context))
            ops->event("rollback-relro-failed", "", ops->context);
    }
    return false;
}

#endif
