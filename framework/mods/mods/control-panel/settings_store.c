/* SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "settings_store.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum {
    WTFG3_STORE_MAGIC = 0,
    WTFG3_STORE_LAYOUT = 8,
    WTFG3_STORE_LENGTH = 10,
    WTFG3_STORE_SEQ = 12,
    WTFG3_STORE_CHECK = 16,
    WTFG3_STORE_PAYLOAD = 20,
    WTFG3_STORE_LAYOUT_1 = 1,
    WTFG3_STORE_LENGTH_1 = 4,
};

static const char wtfg3_store_magic[8] = {'o', 'd', 'j', 'i', 'c', 'p', 's', 't'};

void wtfg3_settings_defaults(struct wtfg3_settings *settings)
{
    settings->panel_sounds = true;
}

uint32_t wtfg3_adler32(const unsigned char *data, size_t size)
{
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return b << 16 | a;
}

static void wtfg3_put16(unsigned char *at, uint16_t value)
{
    at[0] = (unsigned char)value;
    at[1] = (unsigned char)(value >> 8);
}

static void wtfg3_put32(unsigned char *at, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        at[i] = (unsigned char)(value >> (8 * i));
}

static uint16_t wtfg3_get16(const unsigned char *at)
{
    return (uint16_t)(at[0] | at[1] << 8);
}

static uint32_t wtfg3_get32(const unsigned char *at)
{
    return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 |
           (uint32_t)at[3] << 24;
}

/* Adler-32 of [0, 20 + length) with the check field as zero. */
static uint32_t wtfg3_store_check(const unsigned char slot[WTFG3_STORE_SLOT], uint16_t length)
{
    unsigned char copy[WTFG3_STORE_SLOT];
    memcpy(copy, slot, sizeof(copy));
    memset(copy + WTFG3_STORE_CHECK, 0, 4);
    return wtfg3_adler32(copy, WTFG3_STORE_PAYLOAD + (size_t)length);
}

void wtfg3_store_encode(const struct wtfg3_settings *settings, uint32_t seq,
                       unsigned char slot[WTFG3_STORE_SLOT])
{
    memset(slot, 0, WTFG3_STORE_SLOT);
    memcpy(slot + WTFG3_STORE_MAGIC, wtfg3_store_magic, sizeof(wtfg3_store_magic));
    wtfg3_put16(slot + WTFG3_STORE_LAYOUT, WTFG3_STORE_LAYOUT_1);
    wtfg3_put16(slot + WTFG3_STORE_LENGTH, WTFG3_STORE_LENGTH_1);
    wtfg3_put32(slot + WTFG3_STORE_SEQ, seq);
    slot[WTFG3_STORE_PAYLOAD] = settings->panel_sounds ? 1 : 0;
    wtfg3_put32(slot + WTFG3_STORE_CHECK, wtfg3_store_check(slot, WTFG3_STORE_LENGTH_1));
}

bool wtfg3_store_decode(const unsigned char slot[WTFG3_STORE_SLOT], struct wtfg3_settings *settings,
                       uint32_t *seq)
{
    if (memcmp(slot + WTFG3_STORE_MAGIC, wtfg3_store_magic, sizeof(wtfg3_store_magic)) ||
        wtfg3_get16(slot + WTFG3_STORE_LAYOUT) != WTFG3_STORE_LAYOUT_1 ||
        wtfg3_get16(slot + WTFG3_STORE_LENGTH) != WTFG3_STORE_LENGTH_1 ||
        wtfg3_get32(slot + WTFG3_STORE_CHECK) != wtfg3_store_check(slot, WTFG3_STORE_LENGTH_1))
        return false;
    const unsigned char *payload = slot + WTFG3_STORE_PAYLOAD;
    if (payload[0] > 1 || payload[1] || payload[2] || payload[3])
        return false;
    for (size_t i = WTFG3_STORE_PAYLOAD + WTFG3_STORE_LENGTH_1; i < WTFG3_STORE_SLOT; ++i)
        if (slot[i])
            return false;
    settings->panel_sounds = payload[0] == 1;
    *seq = wtfg3_get32(slot + WTFG3_STORE_SEQ);
    return true;
}

int wtfg3_store_pick(const unsigned char *file, size_t size, struct wtfg3_store_state *state)
{
    struct wtfg3_settings value[2];
    uint32_t seq[2] = {0, 0};
    bool valid[2];
    for (unsigned i = 0; i < 2; ++i)
        valid[i] = file && size >= (i + 1) * WTFG3_STORE_SLOT &&
                   wtfg3_store_decode(file + i * WTFG3_STORE_SLOT, &value[i], &seq[i]);
    int slot = -1;
    if (valid[0] && valid[1])
        slot = (int32_t)(seq[1] - seq[0]) > 0 ? 1 : 0;
    else if (valid[0] || valid[1])
        slot = valid[0] ? 0 : 1;
    state->slot = slot;
    if (slot < 0) {
        wtfg3_settings_defaults(&state->value);
        state->seq = 0;
    } else {
        state->value = value[slot];
        state->seq = seq[slot];
    }
    return slot;
}

bool wtfg3_store_load(const char *path, struct wtfg3_store_state *state, int *error)
{
    unsigned char file[WTFG3_STORE_FILE];
    size_t size = 0;
    *error = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        *error = errno;
    } else {
        while (size < sizeof(file)) {
            ssize_t got = read(fd, file + size, sizeof(file) - size);
            if (got < 0 && errno == EINTR)
                continue;
            if (got <= 0) {
                if (got < 0)
                    *error = errno;
                break;
            }
            size += (size_t)got;
        }
        close(fd);
    }
    return wtfg3_store_pick(*error ? NULL : file, size, state) >= 0;
}

bool wtfg3_store_save(const char *path, struct wtfg3_store_state *state,
                     const struct wtfg3_settings *value, int *error)
{
    unsigned slot = state->slot == 0 ? 1u : 0u;
    uint32_t seq = state->seq + 1;
    unsigned char bytes[WTFG3_STORE_SLOT];
    wtfg3_store_encode(value, seq, bytes);
    *error = 0;
    int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        *error = errno;
        return false;
    }
    size_t done = 0;
    while (done < sizeof(bytes)) {
        ssize_t put = pwrite(fd, bytes + done, sizeof(bytes) - done,
                             (off_t)(slot * WTFG3_STORE_SLOT + done));
        if (put < 0 && errno == EINTR)
            continue;
        if (put <= 0) {
            *error = put < 0 ? errno : EIO;
            break;
        }
        done += (size_t)put;
    }
    /* A new file is sized to both slots at once (the other one zero, invalid). */
    struct stat st;
    if (!*error && fstat(fd, &st) == 0 && st.st_size < (off_t)WTFG3_STORE_FILE &&
        ftruncate(fd, (off_t)WTFG3_STORE_FILE) != 0)
        *error = errno;
    if (!*error && fsync(fd) != 0)
        *error = errno;
    if (close(fd) != 0 && !*error)
        *error = errno;
    if (*error)
        return false;
    state->slot = (int)slot;
    state->seq = seq;
    state->value = *value;
    return true;
}
