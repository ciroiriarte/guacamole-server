/*
 * Licensed to the Apache Software Foundation (ASF) under one
 * or more contributor license agreements.  See the NOTICE file
 * distributed with this work for additional information
 * regarding copyright ownership.  The ASF licenses this file
 * to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance
 * with the License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing,
 * software distributed under the License is distributed on an
 * "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
 * KIND, either express or implied.  See the License for the
 * specific language governing permissions and limitations
 * under the License.
 */

#include "display.h"
#include "input.h"
#include "spice.h"

#include <CUnit/CUnit.h>
#include <guacamole/rect.h>

#include <limits.h>
#include <pthread.h>
#include <string.h>

/**
 * Arranges monitors having the given requested left offset, top offset, width
 * and height, and verifies that each is placed at the given position.
 */
static void assert_arranged(const int (*requested)[4],
        const int (*expected)[2], int count) {

    guac_spice_client spice_client;
    memset(&spice_client, 0, sizeof(spice_client));
    spice_client.monitors_count = count;

    for (int i = 0; i < count; i++) {
        guac_spice_monitor* monitor = &spice_client.monitors[i];
        monitor->requested_left = requested[i][0];
        monitor->requested_top = requested[i][1];
        monitor->width = requested[i][2];
        monitor->height = requested[i][3];
    }

    guac_spice_arrange_monitors(&spice_client);

    for (int i = 0; i < count; i++) {
        CU_ASSERT_EQUAL(spice_client.monitors[i].x_position, i);
        CU_ASSERT_EQUAL(spice_client.monitors[i].left_offset, expected[i][0]);
        CU_ASSERT_EQUAL(spice_client.monitors[i].top_offset, expected[i][1]);
    }

}

/**
 * Verifies that monitors are placed in a row if the client does not provide
 * left offsets.
 */
void test_display__arrange_row(void) {
    const int requested[3][4] = {
        { 0, 0, 1000, 800 }, { INT_MIN, 0, 1200, 800 }, { INT_MIN, 40, 800, 600 }
    };
    const int expected[3][2] = { { 0, 0 }, { 1000, 0 }, { 2200, 40 } };
    assert_arranged(requested, expected, 3);
}

/**
 * Verifies that monitors can be placed to the left of and above the primary
 * monitor, without space between them and without any negative offset.
 */
void test_display__arrange_left_above(void) {
    const int requested[3][4] = {
        { 0, 0, 1000, 800 }, { -1300, 40, 1200, 800 }, { 0, -950, 1000, 700 }
    };
    const int expected[3][2] = { { 1200, 700 }, { 0, 740 }, { 1200, 0 } };
    assert_arranged(requested, expected, 3);
}

/**
 * Verifies that the display is sent again only if the regions held by browser
 * windows have changed.
 */
void test_display__published_monitors_changed(void) {

    guac_spice_client spice_client;
    memset(&spice_client, 0, sizeof(spice_client));
    pthread_mutex_init(&spice_client.layout_lock, NULL);

    const int ids[2] = { 0, 1 };
    guac_rect monitors[2];
    guac_rect_init(&monitors[0], 0, 0, 1000, 800);
    guac_rect_init(&monitors[1], 1000, 0, 1000, 800);

    /* The only monitor is first reported at the position it had before, such
     * that its window holds nothing of the region that it is then given */
    CU_ASSERT_TRUE(guac_spice_display_set_published_monitors(&spice_client, &monitors[1], ids, 1));
    CU_ASSERT_TRUE(guac_spice_display_set_published_monitors(&spice_client, monitors, ids, 1));
    CU_ASSERT_FALSE(guac_spice_display_set_published_monitors(&spice_client, monitors, ids, 1));

    /* A second monitor is added, and then nothing changes */
    CU_ASSERT_TRUE(guac_spice_display_set_published_monitors(&spice_client, monitors, ids, 2));
    CU_ASSERT_FALSE(guac_spice_display_set_published_monitors(&spice_client, monitors, ids, 2));

    /* The monitors swap places */
    guac_rect swapped[2] = { monitors[1], monitors[0] };
    CU_ASSERT_TRUE(guac_spice_display_set_published_monitors(&spice_client, swapped, ids, 2));
    CU_ASSERT_EQUAL(spice_client.published_monitors[0].left, 1000);

    /* The regions belong to other windows than before */
    const int other_ids[2] = { 0, 2 };
    CU_ASSERT_TRUE(guac_spice_display_set_published_monitors(&spice_client, swapped, other_ids, 2));

    /* The primary window needs what was in the region of the second */
    CU_ASSERT_TRUE(guac_spice_display_set_published_monitors(&spice_client, monitors, ids, 1));
    CU_ASSERT_EQUAL(spice_client.published_monitors_count, 1);

    pthread_mutex_destroy(&spice_client.layout_lock);

}

/**
 * Verifies that pointer positions are converted to be relative to the monitor
 * containing them, whichever side of the primary monitor that is on.
 */
void test_display__locate_pointer(void) {

    guac_spice_client spice_client;
    memset(&spice_client, 0, sizeof(spice_client));
    pthread_mutex_init(&spice_client.layout_lock, NULL);

    /* Without any layout, the position is that within the whole display */
    int x = 1500, y = 20;
    CU_ASSERT_EQUAL(guac_spice_display_locate_pointer(&spice_client, &x, &y), 0);
    CU_ASSERT(x == 1500 && y == 20);

    /* The second monitor is to the left of the primary monitor and lower */
    const int ids[2] = { 0, 2 };
    guac_rect monitors[2];
    guac_rect_init(&monitors[0], 1200, 0, 1000, 800);
    guac_rect_init(&monitors[1], 0, 40, 1200, 800);
    guac_spice_display_set_published_monitors(&spice_client, monitors, ids, 2);

    CU_ASSERT_EQUAL(guac_spice_display_locate_pointer(&spice_client, &x, &y), 0);
    CU_ASSERT(x == 300 && y == 20);

    x = 1199; y = 40;
    CU_ASSERT_EQUAL(guac_spice_display_locate_pointer(&spice_client, &x, &y), 2);
    CU_ASSERT(x == 1199 && y == 0);

    /* Positions outside all monitors are moved into the closest */
    x = 100; y = 10;
    CU_ASSERT_EQUAL(guac_spice_display_locate_pointer(&spice_client, &x, &y), 2);
    CU_ASSERT(x == 100 && y == 0);

    x = 2200; y = -5;
    CU_ASSERT_EQUAL(guac_spice_display_locate_pointer(&spice_client, &x, &y), 0);
    CU_ASSERT(x == 999 && y == 0);

    pthread_mutex_destroy(&spice_client.layout_lock);

}
