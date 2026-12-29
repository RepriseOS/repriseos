/* SPDX-License-Identifier: GPL-3.0-only */

/* The id set against a plain table. */

#include "queue_test.h"
#include <stdio.h>

int main(void)
{
    struct player_ids ids = {0};
    static uint8_t in[4096];
    srand(7);
    REQUIRE(!player_ids_has(&ids, 1));
    for (uint32_t id = 1; id < 4095; id++)
        if (rand() % 3) {
            REQUIRE(player_ids_add(&ids, id, test_resize));
            in[id] = 1;
        }
    for (uint32_t id = 0; id < 4096; id++)
        REQUIRE(player_ids_has(&ids, id) == in[id]);
    player_ids_clear(&ids, test_resize);

    /* An album is one range. Without memory none is lost. */
    for (uint32_t id = 100; id < 65636; id++)
        REQUIRE(player_ids_add(&ids, id, test_resize));
    REQUIRE(ids.count == 1);
    uint32_t next = 70000;
    for (; ids.count < ids.capacity; next += 2)
        REQUIRE(player_ids_add(&ids, next, test_resize));
    no_memory = 1;
    REQUIRE(!player_ids_add(&ids, next, test_resize) && !player_ids_has(&ids, next));
    REQUIRE(player_ids_has(&ids, 100) && player_ids_has(&ids, next - 2));
    REQUIRE(!player_ids_has(&ids, 99) && !player_ids_has(&ids, 65636));
    player_ids_clear(&ids, test_resize);
    REQUIRE(!player_ids_has(&ids, 100));
    puts("ids: passed");
    return 0;
}
