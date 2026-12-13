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
#include "spice.h"

#include <CUnit/CUnit.h>
#include <guacamole/rect.h>

#include <pthread.h>
#include <string.h>

/**
 * Initializes the given SPICE client with the given published monitor
 * regions.
 */
static void init_layout(guac_spice_client* spice_client,
        const int (*regions)[4], int count) {

    memset(spice_client, 0, sizeof(*spice_client));
    pthread_mutex_init(&spice_client->layout_lock, NULL);

    for (int i = 0; i < count; i++)
        guac_rect_init(&spice_client->published_monitors[i], regions[i][0],
                regions[i][1], regions[i][2], regions[i][3]);

    spice_client->published_monitors_count = count;

}

/**
 * Verifies that copies within a single published monitor stay copies, and
 * that copies whose source or destination crosses into another monitor, or
 * outside every monitor, are sent as images.
 */
void test_display__decompose_copy(void) {

    /* Two monitors side by side, the second taller than the first */
    const int regions[2][4] = {
        { 0,    0, 2392, 1349 },
        { 2392, 0, 2448, 1573 }
    };

    guac_spice_client spice_client;
    init_layout(&spice_client, regions, 2);

    /* Within the first monitor, and within the second */
    CU_ASSERT_FALSE(guac_spice_display_should_decompose_copy(&spice_client,
                0, 0, 64, 64, 128, 128));
    CU_ASSERT_FALSE(guac_spice_display_should_decompose_copy(&spice_client,
                2392, 1408, 320, 64, 2600, 100));

    /* Touching the last column of the first monitor only */
    CU_ASSERT_FALSE(guac_spice_display_should_decompose_copy(&spice_client,
                2328, 0, 64, 64, 0, 0));

    /* From the first monitor to the second (the observed failure) */
    CU_ASSERT_TRUE(guac_spice_display_should_decompose_copy(&spice_client,
                872, 1408, 320, 64, 3264, 1408));

    /* Source straddling the edge between the monitors */
    CU_ASSERT_TRUE(guac_spice_display_should_decompose_copy(&spice_client,
                2360, 0, 64, 64, 2500, 0));

    /* Source below the first monitor, where no monitor exists */
    CU_ASSERT_TRUE(guac_spice_display_should_decompose_copy(&spice_client,
                100, 1400, 64, 64, 100, 100));

    pthread_mutex_destroy(&spice_client.layout_lock);

}

/**
 * Verifies that nothing is decomposed with a single published monitor, and
 * that everything is when the layout is being updated concurrently.
 */
void test_display__decompose_copy_single_and_locked(void) {

    const int one[1][4] = { { 0, 0, 1920, 1080 } };
    const int two[2][4] = { { 0, 0, 1920, 1080 }, { 1920, 0, 1920, 1080 } };

    guac_spice_client spice_client;

    init_layout(&spice_client, one, 1);
    CU_ASSERT_FALSE(guac_spice_display_should_decompose_copy(&spice_client,
                0, 0, 1920, 1080, 0, 0));
    pthread_mutex_destroy(&spice_client.layout_lock);

    init_layout(&spice_client, two, 2);
    pthread_mutex_lock(&spice_client.layout_lock);
    CU_ASSERT_TRUE(guac_spice_display_should_decompose_copy(&spice_client,
                0, 0, 64, 64, 128, 128));
    pthread_mutex_unlock(&spice_client.layout_lock);
    pthread_mutex_destroy(&spice_client.layout_lock);

}
