#define _GNU_SOURCE
#include "analog_source_ipc.h"
#include "analog_source_contract.h"

#include <assert.h>
#include <limits.h>
#include <stdalign.h>
#include <stdio.h>
#include <sys/wait.h>

enum { PAGE_SIZE = 4096, WORDS_PER_PAGE = PAGE_SIZE / sizeof(uintptr_t) };

static void assert_menu_command(const char *path, const char *expected)
{
    char command[32];
    FILE *file = fopen(path, "rb");
    assert(file);
    size_t size = fread(command, 1, sizeof(command), file);
    assert(!ferror(file) && fclose(file) == 0);
    assert(size == strlen(expected) && memcmp(command, expected, size) == 0);
}

static void test_menu_commands(void)
{
    char dir[] = "/tmp/analog-source-test.XXXXXX";
    char path[sizeof(dir) + sizeof("/menu.cmd")];
    assert(mkdtemp(dir));
    assert(snprintf(path, sizeof(path), "%s/menu.cmd", dir) > 0);

    assert(wtfg3_menu_selection(false, -1, false) == WTFG3_MENU_NONE);
    assert(wtfg3_menu_selection(false, 2, false) == WTFG3_MENU_NONE);
    assert(wtfg3_menu_selection(true, 0, true) == WTFG3_MENU_NONE);
    assert(wtfg3_menu_selection(true, 1, false) == WTFG3_MENU_NONE);
    assert(access(path, F_OK) == -1 && errno == ENOENT);

    enum wtfg3_menu_action confirm = wtfg3_menu_selection(false, 1, false);
    enum wtfg3_menu_action cancel = wtfg3_menu_selection(false, 0, true);
    enum wtfg3_menu_action stock = wtfg3_menu_selection(true, 1, true);

    assert(wtfg3_publish_menu_command(path, confirm, 0) == 0);
    assert_menu_command(path, "analog\n");
    assert(wtfg3_publish_menu_command(path, cancel, 0) == EEXIST);
    assert_menu_command(path, "analog\n");

    pid_t consumer = fork();
    assert(consumer >= 0);
    if (consumer == 0) {
        usleep(40000);
        assert_menu_command(path, "analog\n");
        assert(unlink(path) == 0);
        _exit(0);
    }
    assert(wtfg3_publish_menu_command(path, cancel, 50) == 0);
    int status;
    assert(waitpid(consumer, &status, 0) == consumer);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert_menu_command(path, "close\n");
    assert(unlink(path) == 0);

    assert(wtfg3_publish_menu_command(path, stock, 0) == 0);
    assert_menu_command(path, "close\n");
    assert(unlink(path) == 0);
    assert(rmdir(dir) == 0);
    assert(wtfg3_publish_menu_command(path, confirm, 0) == ENOENT);
}

static void test_indices(void)
{
    for (int count = -2; count <= 15; ++count) {
        bool valid_count = count >= 0 && count <= 13;
        assert(wtfg3_valid_stock_count(count) == valid_count);
        for (int index = -2; index <= 15; ++index) {
            bool stock = valid_count && index >= 0 && index < count;
            assert(wtfg3_stock_index(count, index) == stock);
            assert(wtfg3_route_index(count, index, -1) == (stock ? WTFG3_STOCK : WTFG3_REJECT));
            enum wtfg3_index_route appending = WTFG3_REJECT;
            if (stock)
                appending = WTFG3_STOCK;
            else if (valid_count && index == count)
                appending = WTFG3_CUSTOM;
            assert(wtfg3_route_index(count, index, count) == appending);
            for (int button = -1; button <= 2; ++button)
                assert(wtfg3_stock_commit(count, index, button) ==
                       (stock && (button == 0 || button == 1)));
        }
    }
    assert(wtfg3_route_index(13, 13, 13) == WTFG3_CUSTOM);
    assert(wtfg3_route_index(13, 14, 13) == WTFG3_REJECT);
    assert(wtfg3_route_index(0, 0, 0) == WTFG3_CUSTOM);
    assert(wtfg3_route_index(7, 6, 6) == WTFG3_REJECT);
    assert(wtfg3_route_index(5, 6, 6) == WTFG3_REJECT);
    assert(wtfg3_route_index(13, INT_MIN, 13) == WTFG3_REJECT);
    assert(wtfg3_route_index(13, INT_MAX, 13) == WTFG3_REJECT);
    assert(!wtfg3_stock_commit(INT_MAX, 12, 1));
    assert(!wtfg3_stock_commit(13, 13, 1));
}

static void test_build_id(void)
{
    static const unsigned char build_id[WTFG3_BUILD_ID_SIZE] = {
        0x54, 0x32, 0x3d, 0xa7, 0x52, 0x60, 0x04, 0xb9,
        0xe5, 0xc3, 0xd7, 0x5d, 0x17, 0x25, 0x39, 0xe5
    };
    unsigned char notes[88] = {
        8, 0, 0, 0, 4, 0, 0, 0, 1, 0, 0, 0,
        'A', 'n', 'd', 'r', 'o', 'i', 'd', 0, 28, 0, 0, 0,
        4, 0, 0, 0, 16, 0, 0, 0, 3, 0, 0, 0, 'G', 'N', 'U', 0,
    };
    memcpy(notes + 40, build_id, sizeof(build_id));
    assert(wtfg3_has_build_id(notes, 56, build_id));
    for (size_t size = 0; size < 56; ++size)
        assert(!wtfg3_has_build_id(notes, size, build_id));
    assert(!wtfg3_has_build_id(notes, 57, build_id));
    memcpy(notes + 56, notes + 24, 32);
    assert(!wtfg3_has_build_id(notes, sizeof(notes), build_id));
    notes[55] ^= 1;
    assert(!wtfg3_has_build_id(notes, 56, build_id));
    notes[55] ^= 1;
    notes[39] = 'X';
    assert(!wtfg3_has_build_id(notes, 56, build_id));
    notes[39] = 0;
    notes[31] = 0xff;
    assert(!wtfg3_has_build_id(notes, 56, build_id));
}

struct mock_pages {
    bool writable[2];
    int protect_calls;
    int fail_call;
    bool mismatch_after_open;
    bool race_after_swap;
    int swapped;
    int restored;
    int rejected;
};

alignas(PAGE_SIZE) static uintptr_t slots[2][WORDS_PER_PAGE];

static bool mock_protect(uintptr_t address, bool writable, void *context)
{
    struct mock_pages *mock = context;
    int page = address == (uintptr_t)slots[0] ? 0 : 1;
    assert(address == (uintptr_t)slots[page]);
    assert(mock->writable[page] != writable);
    if (++mock->protect_calls == mock->fail_call)
        return false;
    mock->writable[page] = writable;
    if (mock->mismatch_after_open && mock->protect_calls == 2)
        slots[1][0] = 999;
    return true;
}

static void mock_event(const char *step, const char *name, void *context)
{
    (void)name;
    struct mock_pages *mock = context;
    if (!strcmp(step, "slot-installed")) {
        ++mock->swapped;
        if (mock->race_after_swap && mock->swapped == 1)
            slots[1][0] = 999;
    } else if (!strcmp(step, "slot-restored")) {
        ++mock->restored;
    } else if (!strcmp(step, "slot-mismatch") || !strcmp(step, "cas-mismatch")) {
        ++mock->rejected;
    } else {
        assert(!"unexpected rollback failure");
    }
}

enum scenario { SUCCESS, MISMATCH, LATE_MISMATCH, CAS_RACE, PROTECT_FAIL };

static void test_transaction(enum scenario scenario, int failure)
{
    struct mock_pages mock = {.fail_call = failure};
    const struct wtfg3_patch_ops ops = {mock_protect, mock_event, &mock};
    struct wtfg3_patch patches[WTFG3_PATCH_COUNT];
    for (size_t i = 0; i < WTFG3_PATCH_COUNT; ++i) {
        uintptr_t *slot = &slots[i % 2][i / 2];
        *slot = i + 100;
        patches[i] = (struct wtfg3_patch){"slot", slot, *slot, i + 200};
    }
    if (scenario == MISMATCH)
        *patches[failure].slot = 999;
    mock.fail_call = scenario == PROTECT_FAIL ? failure : 0;
    mock.mismatch_after_open = scenario == LATE_MISMATCH;
    mock.race_after_swap = scenario == CAS_RACE;
    assert(wtfg3_install_slots(patches, &ops, PAGE_SIZE) == (scenario == SUCCESS));

    for (size_t i = 0; i < WTFG3_PATCH_COUNT; ++i) {
        uintptr_t expected = scenario == SUCCESS ? patches[i].replacement : patches[i].original;
        if ((scenario == MISMATCH && i == (size_t)failure) ||
            ((scenario == LATE_MISMATCH || scenario == CAS_RACE) && i == 1))
            expected = 999;
        assert(*patches[i].slot == expected);
    }
    assert(!mock.writable[0] && !mock.writable[1]);
    if (scenario == MISMATCH)
        assert(mock.protect_calls == 0 && mock.swapped == 0 && mock.rejected == 1);
    if (scenario == LATE_MISMATCH)
        assert(mock.protect_calls == 4 && mock.swapped == 0 && mock.rejected == 1);
    if (scenario == CAS_RACE)
        assert(mock.swapped == 1 && mock.restored == 1 && mock.rejected == 1);
    if (scenario == PROTECT_FAIL && failure >= 3)
        assert(mock.swapped == WTFG3_PATCH_COUNT && mock.restored == mock.swapped);
    if (scenario == SUCCESS)
        assert(mock.swapped == WTFG3_PATCH_COUNT && mock.protect_calls == 4);
}

int main(void)
{
    test_build_id();
    test_indices();
    test_menu_commands();
    test_transaction(SUCCESS, 0);
    for (int slot = 0; slot < WTFG3_PATCH_COUNT; ++slot)
        test_transaction(MISMATCH, slot);
    test_transaction(LATE_MISMATCH, 0);
    test_transaction(CAS_RACE, 0);
    for (int operation = 1; operation <= 4; ++operation)
        test_transaction(PROTECT_FAIL, operation);
    puts("PASS: GNU Build ID, LUT routing, stock commit, 13 RELRO transaction scenarios");
    puts("PASS: menu IPC confirm, cancel, stock, busy mailbox and missing directory");
    return 0;
}
