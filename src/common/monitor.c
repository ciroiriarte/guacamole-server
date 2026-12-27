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

#include "common/monitor.h"

#include <guacamole/mem.h>
#include <guacamole/rect.h>

#include <limits.h>
#include <stdbool.h>

/**
 * Returns the region occupied by the given monitor, relative to the top-left
 * corner of the primary monitor.
 *
 * @param monitor
 *     The monitor to return the region of.
 *
 * @return
 *     The region occupied by the given monitor.
 */
static guac_rect guac_common_monitor_get_region(const guac_common_monitor* monitor) {
    guac_rect region;
    guac_rect_init(&region, monitor->left_offset, monitor->top_offset,
            monitor->width, monitor->height);
    return region;
}

/**
 * Returns the given value, limited to the given range.
 *
 * @param value
 *     The value to limit.
 *
 * @param min
 *     The smallest value to return.
 *
 * @param max
 *     The largest value to return.
 *
 * @return
 *     The value within the given range that is closest to the given value.
 */
static int guac_common_monitor_clamp(int value, int min, int max) {
    return value < min ? min : (value > max ? max : value);
}

/**
 * Places the given monitor at the free position closest to the given position
 * where it touches at least one of the monitors that have already been placed
 * and does not overlap any of them.
 *
 * @param monitor
 *     The monitor to place.
 *
 * @param left
 *     The desired left offset of the monitor.
 *
 * @param top
 *     The desired top offset of the monitor.
 *
 * @param placed
 *     The regions of all monitors that have already been placed.
 *
 * @param placed_count
 *     The number of monitors that have already been placed. There must be at
 *     least one.
 */
static void guac_common_place_monitor(guac_common_monitor* monitor,
        int left, int top, const guac_rect* placed, int placed_count) {

    int width = monitor->width;
    int height = monitor->height;
    long long best_distance = LLONG_MAX;

    for (int i = 0; i < placed_count; i++) {

        const guac_rect* other = &placed[i];

        /* When moved along the side of another monitor, the monitor must
         * still touch that side */
        int side_left = guac_common_monitor_clamp(left, other->left - width + 1, other->right - 1);
        int side_top = guac_common_monitor_clamp(top, other->top - height + 1, other->bottom - 1);

        const int candidates[4][2] = {
            { other->right,         side_top              },
            { other->left - width,  side_top              },
            { side_left,            other->bottom         },
            { side_left,            other->top - height   }
        };

        for (int j = 0; j < 4; j++) {

            guac_rect candidate;
            guac_rect_init(&candidate, candidates[j][0], candidates[j][1],
                    width, height);

            /* There is always at least one candidate which does not overlap
             * anything: that beyond the right side of the rightmost monitor */
            bool overlaps = false;
            for (int k = 0; k < placed_count && !overlaps; k++)
                overlaps = guac_rect_intersects(&candidate, &placed[k]);

            if (overlaps)
                continue;

            long long x_distance = (long long) candidate.left - left;
            long long y_distance = (long long) candidate.top - top;
            long long distance = x_distance * x_distance + y_distance * y_distance;

            if (distance < best_distance) {
                best_distance = distance;
                monitor->left_offset = candidate.left;
                monitor->top_offset = candidate.top;
            }

        }

    }

}

void guac_common_arrange_monitors(guac_common_monitor* monitors, int count) {

    if (count < 1)
        return;

    guac_common_monitor* primary = &monitors[0];
    primary->left_offset = 0;
    primary->top_offset = 0;

    guac_rect* placed = guac_mem_alloc(count, sizeof(guac_rect));
    bool* done = guac_mem_zalloc(count, sizeof(bool));
    int placed_count = 0;

    placed[placed_count++] = guac_common_monitor_get_region(primary);
    done[0] = true;

    while (placed_count < count) {

        /* Place monitors in order of their distance from the primary monitor,
         * so that each has the monitors between it and the primary monitor to
         * be placed against. Those without a meaningful position are last. */
        int next = -1;
        long long next_distance = LLONG_MAX;

        for (int i = 1; i < count; i++) {

            if (done[i])
                continue;

            const guac_common_monitor* monitor = &monitors[i];
            long long distance = LLONG_MAX;

            if (monitor->requested_left != INT_MIN) {

                /* Position of the center of the monitor, relative to the
                 * top-left corner of the primary monitor */
                int x = monitor->requested_left + monitor->width / 2;
                int y = monitor->requested_top + monitor->height / 2;

                if (x < 0 || x >= primary->width
                        || y < 0 || y >= primary->height) {
                    long long x_distance = x - primary->width / 2;
                    long long y_distance = y - primary->height / 2;
                    distance = x_distance * x_distance + y_distance * y_distance;
                }

            }

            if (next == -1 || distance < next_distance) {
                next = i;
                next_distance = distance;
            }

        }

        guac_common_monitor* monitor = &monitors[next];
        int left = monitor->requested_left;
        if (next_distance == LLONG_MAX) {
            left = 0;
            for (int i = 0; i < placed_count; i++)
                left = placed[i].right > left ? placed[i].right : left;
        }

        guac_common_place_monitor(monitor, left, monitor->requested_top,
                placed, placed_count);

        placed[placed_count++] = guac_common_monitor_get_region(monitor);
        done[next] = true;

    }

    guac_mem_free(done);
    guac_mem_free(placed);

}
