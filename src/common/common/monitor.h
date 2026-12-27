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

#ifndef GUAC_COMMON_MONITOR_H
#define GUAC_COMMON_MONITOR_H

/**
 * The size and position of one monitor of a multi-monitor desktop.
 */
typedef struct guac_common_monitor {

    /**
     * The width of the monitor, in pixels.
     */
    int width;

    /**
     * The height of the monitor, in pixels.
     */
    int height;

    /**
     * The offset of the left side of the monitor from the left side of the
     * primary monitor as requested by the client, in pixels, or INT_MIN if the
     * client did not provide one.
     */
    int requested_left;

    /**
     * The offset of the top of the monitor from the top of the primary
     * monitor as requested by the client, in pixels.
     */
    int requested_top;

    /**
     * The offset of the left side of the monitor from the left side of the
     * primary monitor, in pixels, as assigned by
     * guac_common_arrange_monitors(). This is negative if the monitor starts
     * to the left of the primary monitor.
     */
    int left_offset;

    /**
     * The offset of the top of the monitor from the top of the primary
     * monitor, in pixels, as assigned by guac_common_arrange_monitors(). This
     * is negative if the monitor starts above the primary monitor.
     */
    int top_offset;

} guac_common_monitor;

/**
 * Assigns the top_offset and left_offset of each of the given monitors, such
 * that the arrangement is as close as possible to that requested by the client
 * while being acceptable to the remote desktop: the primary monitor is at (0, 0),
 * no monitors overlap, and each monitor touches another.
 *
 * The positions requested by clients cannot be used as they are. They are the
 * positions of browser windows, which typically have space between them (the
 * borders and toolbars of those windows) or overlap. A monitor whose window is
 * mostly in front of the primary monitor's window has no meaningful position,
 * nor has a monitor whose left offset is not known. The preferred position of
 * such a monitor is to the right of all monitors that have already been
 * placed, at its requested top offset. Every monitor is placed at the
 * acceptable position closest to its preferred position, which is not
 * necessarily in the same direction: a monitor requested far below the bottom
 * of its neighbors may be placed below them rather than beside them.
 *
 * @param monitors
 *     The monitors to arrange. The first is the primary monitor.
 *
 * @param count
 *     The number of monitors.
 */
void guac_common_arrange_monitors(guac_common_monitor* monitors, int count);

#endif
