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

#ifndef GUAC_SPICE_DISPLAY_H
#define GUAC_SPICE_DISPLAY_H

#include <guacamole/client.h>
#include <stdbool.h>
#include <spice-client.h>

/**
 * Connects the necessary signal handlers to the given SPICE display channel so
 * that the remote framebuffer is mirrored into the guac_display of the given
 * client.
 *
 * @param client
 *     The guac_client associated with the SPICE connection.
 *
 * @param channel
 *     The SPICE display channel to handle.
 */
void guac_spice_display_channel_connect(guac_client* client,
        SpiceChannel* channel);

/**
 * Decides whether a copy within the default layer must be sent as an image
 * instead, because its source and destination are not both within the same one
 * of the monitor regions last published to the client. Each browser window holds
 * only its own monitor's region of the default layer, so it cannot copy
 * pixels from another monitor's region. Registered with
 * guac_display_set_should_decompose_copy_handler() and called from the
 * guac_display flush; see guac_display_should_decompose_copy_handler.
 *
 * @param closure
 *     The guac_spice_client of the connection.
 *
 * @param src_x
 *     The X coordinate of the source region's top-left corner.
 *
 * @param src_y
 *     The Y coordinate of the source region's top-left corner.
 *
 * @param width
 *     The width of the copied region.
 *
 * @param height
 *     The height of the copied region.
 *
 * @param dst_x
 *     The X coordinate of the destination region's top-left corner.
 *
 * @param dst_y
 *     The Y coordinate of the destination region's top-left corner.
 *
 * @return
 *     true if the copy must be sent as an image, false if it can be sent
 *     as a copy.
 */
bool guac_spice_display_should_decompose_copy(void* closure,
        int src_x, int src_y, int width, int height, int dst_x, int dst_y);

#endif
