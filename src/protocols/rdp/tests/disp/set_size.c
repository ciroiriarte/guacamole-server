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

#include "channels/disp.h"
#include "input.h"
#include "rdp.h"
#include "settings.h"

#include <CUnit/CUnit.h>
#include <guacamole/client.h>
#include <guacamole/user.h>

#include <limits.h>
#include <string.h>

/*
 * Tests for the validation done by guac_rdp_disp_set_size(), whose arguments
 * are sent by the client. Nothing is sent to an RDP server by these tests, as
 * there is no connected display update channel.
 */

/**
 * The number of secondary monitors allowed by the tests.
 */
#define MAX_SECONDARY 2

/**
 * Allocates a display update module which is not connected to an RDP server.
 */
static guac_rdp_disp* alloc_disconnected(void) {

    static guac_rdp_client rdp_client;
    static guac_client client;

    memset(&rdp_client, 0, sizeof(rdp_client));
    memset(&client, 0, sizeof(client));
    client.data = &rdp_client;

    rdp_client.disp = guac_rdp_disp_alloc(&client);
    return rdp_client.disp;

}

/**
 * Requests a 1024x768 monitor with the given index.
 */
static void request_monitor(guac_rdp_disp* disp, guac_rdp_settings* settings,
        int x_position) {
    guac_rdp_disp_set_size(disp, settings, NULL, 1024, 768, x_position, 0, INT_MIN);
}

/**
 * Verifies that monitors can be added in order until the limit is reached, and
 * that requests which would exceed the limit or skip a monitor are ignored.
 */
void test_disp__set_size_limit(void) {

    guac_rdp_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.max_secondary_monitors = MAX_SECONDARY;

    guac_rdp_disp* disp = alloc_disconnected();

    request_monitor(disp, &settings, 0);
    CU_ASSERT_EQUAL(disp->monitors_count, 1);
    CU_ASSERT_EQUAL(disp->monitors[0].requested_width, 1024);

    /* Monitor 1 does not exist yet */
    request_monitor(disp, &settings, 2);
    CU_ASSERT_EQUAL(disp->monitors_count, 1);

    for (int i = 1; i <= MAX_SECONDARY; i++) {
        request_monitor(disp, &settings, i);
        CU_ASSERT_EQUAL(disp->monitors_count, i + 1);
        CU_ASSERT_EQUAL(disp->monitors[i].requested_width, 1024);
    }

    /* Limit reached */
    request_monitor(disp, &settings, MAX_SECONDARY + 1);
    CU_ASSERT_EQUAL(disp->monitors_count, MAX_SECONDARY + 1);

    guac_rdp_disp_free(disp);

}

/**
 * Verifies that monitor indices which are negative, or so large that adding to
 * them would overflow, are ignored.
 */
void test_disp__set_size_invalid_index(void) {

    const int invalid[] = { -1, INT_MIN, INT_MAX - 1, INT_MAX };

    guac_rdp_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.max_secondary_monitors = MAX_SECONDARY;

    guac_rdp_disp* disp = alloc_disconnected();
    request_monitor(disp, &settings, 0);

    for (int i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {

        /* Neither resizing nor closing such a monitor has any effect */
        request_monitor(disp, &settings, invalid[i]);
        guac_rdp_disp_set_size(disp, &settings, NULL, 0, 0, invalid[i], 0, INT_MIN);

        CU_ASSERT_EQUAL(disp->monitors_count, 1);
        CU_ASSERT_EQUAL(disp->monitors[0].requested_width, 1024);
        CU_ASSERT_EQUAL(disp->monitors[0].requested_height, 768);

    }

    guac_rdp_disp_free(disp);

}

/**
 * Verifies that sizes sent by the client are converted to the resolution of
 * the remote display, and that sizes which are too large to be converted
 * without overflowing are reduced to the maximum size of a monitor.
 */
void test_disp__set_size_scaled(void) {

    guac_rdp_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.max_secondary_monitors = MAX_SECONDARY;
    settings.resolution = 96;

    guac_rdp_disp* disp = alloc_disconnected();
    guac_rdp_client* rdp_client = (guac_rdp_client*) disp->client->data;
    rdp_client->settings = &settings;

    guac_user user;
    memset(&user, 0, sizeof(user));
    user.client = disp->client;
    user.info.optimal_resolution = 192;

    guac_rdp_user_size_handler(&user, 2048, 1536, 0, 0, INT_MIN);
    CU_ASSERT_EQUAL(disp->monitors_count, 1);
    CU_ASSERT_EQUAL(disp->monitors[0].requested_width, 1024);
    CU_ASSERT_EQUAL(disp->monitors[0].requested_height, 768);

    guac_rdp_user_size_handler(&user, INT_MAX, INT_MAX, 0, 0, INT_MIN);
    CU_ASSERT_EQUAL(disp->monitors[0].requested_width, GUAC_RDP_DISP_MAX_SIZE);
    CU_ASSERT_EQUAL(disp->monitors[0].requested_height, GUAC_RDP_DISP_MAX_SIZE);

    guac_rdp_disp_free(disp);

}
