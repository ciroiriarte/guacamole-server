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
#include "display.h"
#include "input.h"
#include "keyboard.h"
#include "spice.h"

#include <guacamole/client.h>
#include <guacamole/client-constants.h>
#include <guacamole/display.h>
#include <guacamole/recording.h>
#include <guacamole/user.h>
#include <spice-client.h>
#include <spice/vd_agent.h>

#include <limits.h>
#include <stdbool.h>


/**
 * Translates a Guacamole mouse button mask into the equivalent SPICE button
 * state mask (a bitwise OR of SPICE_MOUSE_BUTTON_MASK_* values). Only the
 * primary three buttons are represented within a SPICE button state mask;
 * scroll events are delivered separately as momentary button presses.
 *
 * @param mask
 *     The Guacamole mouse button mask to translate.
 *
 * @return
 *     The equivalent SPICE button state mask.
 */
static int guac_spice_button_mask(int mask) {

    int spice_mask = 0;

    if (mask & GUAC_CLIENT_MOUSE_LEFT)
        spice_mask |= SPICE_MOUSE_BUTTON_MASK_LEFT;

    if (mask & GUAC_CLIENT_MOUSE_MIDDLE)
        spice_mask |= SPICE_MOUSE_BUTTON_MASK_MIDDLE;

    if (mask & GUAC_CLIENT_MOUSE_RIGHT)
        spice_mask |= SPICE_MOUSE_BUTTON_MASK_RIGHT;

    return spice_mask;

}

/*
 * Deferred handlers, run on the SPICE event-loop thread. spice-gtk is not
 * thread-safe, so mouse events generated on Guacamole user threads must be
 * marshalled onto the loop thread via guac_spice_defer_call().
 */

/**
 * Deferred-call handler which presses a SPICE mouse button on the event-loop
 * thread. The live inputs channel is read on the event-loop thread, and the
 * event is dropped if the channel no longer exists.
 *
 * @param call
 *     The deferred call whose client member is the guac_client associated
 *     with the SPICE connection, args[0] is the SPICE button to press, and
 *     args[1] is the SPICE button state mask.
 */
static void guac_spice_do_button_press(guac_spice_deferred_call* call) {

    guac_spice_client* spice_client = (guac_spice_client*) call->client->data;
    SpiceInputsChannel* inputs = spice_client->inputs_channel;

    if (inputs != NULL)
        spice_inputs_channel_button_press(inputs,
                (int) call->args[0], (int) call->args[1]);

}

/**
 * Deferred-call handler which releases a SPICE mouse button on the event-loop
 * thread. The live inputs channel is read on the event-loop thread, and the
 * event is dropped if the channel no longer exists.
 *
 * @param call
 *     The deferred call whose client member is the guac_client associated
 *     with the SPICE connection, args[0] is the SPICE button to release, and
 *     args[1] is the SPICE button state mask.
 */
static void guac_spice_do_button_release(guac_spice_deferred_call* call) {

    guac_spice_client* spice_client = (guac_spice_client*) call->client->data;
    SpiceInputsChannel* inputs = spice_client->inputs_channel;

    if (inputs != NULL)
        spice_inputs_channel_button_release(inputs,
                (int) call->args[0], (int) call->args[1]);

}

/**
 * Deferred-call handler which sends relative pointer motion (used in SPICE
 * server mouse mode) on the event-loop thread. The live inputs channel is read
 * on the event-loop thread, and the motion is dropped if the channel no longer
 * exists.
 *
 * @param call
 *     The deferred call whose client member is the guac_client associated
 *     with the SPICE connection, args[0] and args[1] are the signed horizontal
 *     and vertical motion deltas in pixels, and args[2] is the SPICE button
 *     state mask.
 */
static void guac_spice_do_motion(guac_spice_deferred_call* call) {

    guac_spice_client* spice_client = (guac_spice_client*) call->client->data;
    SpiceInputsChannel* inputs = spice_client->inputs_channel;

    if (inputs != NULL)
        spice_inputs_channel_motion(inputs, (int) call->args[0],
                (int) call->args[1], (int) call->args[2]);

}

/**
 * Deferred-call handler which sends an absolute pointer position (used in
 * SPICE client mouse mode) on the event-loop thread. The live inputs channel
 * is read on the event-loop thread, and the position is dropped if the
 * channel no longer exists.
 *
 * @param call
 *     The deferred call whose client member is the guac_client associated
 *     with the SPICE connection, args[0] and args[1] are the X and Y
 *     coordinates in pixels, args[2] is the index of the display the position
 *     is relative to, and args[3] is the SPICE button state mask.
 */
static void guac_spice_do_position(guac_spice_deferred_call* call) {

    guac_spice_client* spice_client = (guac_spice_client*) call->client->data;
    SpiceInputsChannel* inputs = spice_client->inputs_channel;

    if (inputs == NULL)
        return;

    int x = (int) call->args[0];
    int y = (int) call->args[1];
    int display = 0;

    /*
     * The guest agent adds the position of the given display to the position
     * that it receives. Without the agent, the SPICE server ignores the
     * display and the position is relative to the combined display.
     */
    if (spice_client->agent_connected)
        display = guac_spice_display_locate_pointer(spice_client, &x, &y);

    spice_inputs_channel_position(inputs, x, y, display, (int) call->args[2]);

}

/**
 * Marshals a SPICE mouse button press or release onto the event-loop thread.
 *
 * @param client
 *     The guac_client associated with the SPICE connection through which the
 *     event should be sent.
 *
 * @param button
 *     The SPICE button being pressed or released (one of
 *     SPICE_MOUSE_BUTTON_*).
 *
 * @param mask
 *     The SPICE button state mask to send along with the event.
 *
 * @param pressed
 *     Non-zero if the button is being pressed, zero if it is being released.
 */
static void guac_spice_defer_button(guac_client* client, int button,
        int mask, int pressed) {
    guac_spice_deferred_call* call = g_new0(guac_spice_deferred_call, 1);
    call->handler = pressed ? guac_spice_do_button_press : guac_spice_do_button_release;
    call->client = client;
    call->args[0] = (unsigned int) button;
    call->args[1] = (unsigned int) mask;
    guac_spice_defer_call(call);
}

/**
 * Marshals relative SPICE pointer motion onto the event-loop thread.
 *
 * @param client
 *     The guac_client associated with the SPICE connection through which the
 *     motion should be sent.
 *
 * @param dx
 *     The horizontal motion, in pixels. Negative values move left.
 *
 * @param dy
 *     The vertical motion, in pixels. Negative values move up.
 *
 * @param mask
 *     The SPICE button state mask to send along with the motion.
 */
static void guac_spice_defer_motion(guac_client* client, int dx, int dy,
        int mask) {
    guac_spice_deferred_call* call = g_new0(guac_spice_deferred_call, 1);
    call->handler = guac_spice_do_motion;
    call->client = client;
    call->args[0] = (unsigned int) dx;
    call->args[1] = (unsigned int) dy;
    call->args[2] = (unsigned int) mask;
    guac_spice_defer_call(call);
}

/**
 * Marshals an absolute SPICE pointer position onto the event-loop thread.
 *
 * @param client
 *     The guac_client associated with the SPICE connection through which the
 *     position should be sent.
 *
 * @param x
 *     The X coordinate of the pointer, in pixels.
 *
 * @param y
 *     The Y coordinate of the pointer, in pixels.
 *
 * @param mask
 *     The SPICE button state mask to send along with the position.
 */
static void guac_spice_defer_position(guac_client* client, int x, int y,
        int mask) {
    guac_spice_deferred_call* call = g_new0(guac_spice_deferred_call, 1);
    call->handler = guac_spice_do_position;
    call->client = client;
    call->args[0] = (unsigned int) x;
    call->args[1] = (unsigned int) y;
    call->args[2] = (unsigned int) mask;
    guac_spice_defer_call(call);
}

/**
 * Sends a momentary button press and release for the given SPICE button,
 * relative to the given current button state mask. This is used for scroll
 * wheel events, which Guacamole delivers as transient button presses.
 *
 * @param client
 *     The guac_client associated with the SPICE connection through which the
 *     events should be sent.
 *
 * @param button
 *     The SPICE button to press and release (one of SPICE_MOUSE_BUTTON_*).
 *
 * @param button_state
 *     The current SPICE button state mask.
 */
static void guac_spice_scroll(guac_client* client, int button,
        int button_state) {
    guac_spice_defer_button(client, button, button_state, 1);
    guac_spice_defer_button(client, button, button_state, 0);
}

int guac_spice_user_mouse_handler(guac_user* user, int x, int y, int mask) {

    guac_client* client = user->client;
    guac_spice_client* spice_client = (guac_spice_client*) client->data;

    /* Track current mouse location/state for all connected users */
    guac_display_render_thread_notify_user_moved_mouse(
            spice_client->render_thread, user, x, y, mask);

    /* Report mouse position within recording */
    if (spice_client->recording != NULL)
        guac_recording_report_mouse(spice_client->recording, x, y, mask);

    /*
     * Send SPICE events only once the inputs channel is ready (a cheap
     * early-out; each deferred handler re-checks on the event-loop thread)
     */
    if (spice_client->inputs_channel == NULL)
        return 0;

    int spice_mask = guac_spice_button_mask(mask);
    int prev_mask = guac_spice_button_mask(spice_client->last_mouse_mask);

    /*
     * Update pointer position. SPICE client mouse mode accepts absolute
     * coordinates directly; server mode requires relative motion deltas.
     */
    if (spice_client->mouse_mode == SPICE_MOUSE_MODE_SERVER)
        guac_spice_defer_motion(client,
                x - spice_client->last_mouse_x,
                y - spice_client->last_mouse_y, spice_mask);
    else
        guac_spice_defer_position(client, x, y, spice_mask);

    /*
     * Send press/release events for any of the primary buttons that changed
     * state since the previous mouse event
     */
    if (spice_mask != prev_mask) {

        if ((spice_mask & SPICE_MOUSE_BUTTON_MASK_LEFT)
                != (prev_mask & SPICE_MOUSE_BUTTON_MASK_LEFT))
            guac_spice_defer_button(client, SPICE_MOUSE_BUTTON_LEFT, spice_mask,
                    spice_mask & SPICE_MOUSE_BUTTON_MASK_LEFT);

        if ((spice_mask & SPICE_MOUSE_BUTTON_MASK_MIDDLE)
                != (prev_mask & SPICE_MOUSE_BUTTON_MASK_MIDDLE))
            guac_spice_defer_button(client, SPICE_MOUSE_BUTTON_MIDDLE,
                    spice_mask, spice_mask & SPICE_MOUSE_BUTTON_MASK_MIDDLE);

        if ((spice_mask & SPICE_MOUSE_BUTTON_MASK_RIGHT)
                != (prev_mask & SPICE_MOUSE_BUTTON_MASK_RIGHT))
            guac_spice_defer_button(client, SPICE_MOUSE_BUTTON_RIGHT,
                    spice_mask, spice_mask & SPICE_MOUSE_BUTTON_MASK_RIGHT);

    }

    /*
     * Handle scroll wheel as momentary button presses, triggered on the
     * leading edge of the corresponding Guacamole scroll bit
     */
    if ((mask & GUAC_CLIENT_MOUSE_SCROLL_UP)
            && !(spice_client->last_mouse_mask & GUAC_CLIENT_MOUSE_SCROLL_UP))
        guac_spice_scroll(client, SPICE_MOUSE_BUTTON_UP, spice_mask);

    if ((mask & GUAC_CLIENT_MOUSE_SCROLL_DOWN)
            && !(spice_client->last_mouse_mask & GUAC_CLIENT_MOUSE_SCROLL_DOWN))
        guac_spice_scroll(client, SPICE_MOUSE_BUTTON_DOWN, spice_mask);

    /* Remember state for the next event */
    spice_client->last_mouse_mask = mask;
    spice_client->last_mouse_x = x;
    spice_client->last_mouse_y = y;

    return 0;

}

int guac_spice_user_key_handler(guac_user* user, int keysym, int pressed) {

    guac_client* client = user->client;
    guac_spice_client* spice_client = (guac_spice_client*) client->data;
    int retval = 0;

    /* Report key state within recording */
    if (spice_client->recording != NULL)
        guac_recording_report_key(spice_client->recording, keysym, pressed);

    pthread_rwlock_rdlock(&(spice_client->keyboard_lock));

    /*
     * Serialize mutation of shared keyboard state (user_pressed_keys,
     * key->pressed, keyboard->modifiers) against other keyboard-state
     * writers, as the lock above is held only for read.
     */
    pthread_mutex_lock(&(spice_client->message_lock));

    /*
     * Translate and send the key event only once the inputs channel and
     * keyboard are ready. The keyboard handles mapping the keysym to the
     * appropriate scancode(s) for the negotiated keyboard layout, including
     * any required modifier and lock key synchronization.
     */
    if (spice_client->inputs_channel != NULL && spice_client->keyboard != NULL)
        retval = guac_spice_keyboard_update_keysym(spice_client->keyboard,
                keysym, pressed, GUAC_SPICE_KEY_SOURCE_CLIENT);

    pthread_mutex_unlock(&(spice_client->message_lock));

    pthread_rwlock_unlock(&(spice_client->keyboard_lock));

    return retval;

}

void guac_spice_arrange_monitors(guac_spice_client* spice_client) {

    guac_common_monitor arranged[GUAC_SPICE_MAX_MONITORS];
    int count = spice_client->monitors_count;

    for (int i = 0; i < count; i++) {
        const guac_spice_monitor* monitor = &spice_client->monitors[i];
        arranged[i] = (guac_common_monitor) {
            .width          = monitor->width,
            .height         = monitor->height,
            .requested_left = monitor->requested_left,
            .requested_top  = monitor->requested_top
        };
    }

    guac_common_arrange_monitors(arranged, count);

    /*
     * Offsets are relative to the primary monitor so far, and are negative
     * for monitors above or to the left of it. Make them relative to the
     * combined display instead, as spice-gtk rejects negative positions.
     */
    int min_left = 0, min_top = 0;
    for (int i = 0; i < count; i++) {
        if (arranged[i].left_offset < min_left)
            min_left = arranged[i].left_offset;
        if (arranged[i].top_offset < min_top)
            min_top = arranged[i].top_offset;
    }

    for (int i = 0; i < count; i++) {
        guac_spice_monitor* monitor = &spice_client->monitors[i];
        monitor->x_position = i;
        monitor->left_offset = arranged[i].left_offset - min_left;
        monitor->top_offset = arranged[i].top_offset - min_top;
    }

}

/**
 * The debounce interval, in milliseconds, over which rapid client resize
 * requests are coalesced into a single guest monitors config. A burst of
 * resize requests (e.g. from a primary and secondary monitor window both
 * resizing) results in exactly one config push per interval, giving the guest
 * SPICE agent time to apply the layout rather than being forced to reconfigure
 * on every request (which causes the guest to thrash between clone, extend, and
 * disabled states).
 */
#define GUAC_SPICE_RESIZE_DEBOUNCE_MS 500

/**
 * Sends the monitor layout and the contents of the display again if a window
 * has been opened or closed since this was last done. The guest reports nothing
 * if the resulting layout is one that it already has, as is the case if a
 * window was closed and opened again, but a new window still needs the layout
 * and everything within its region. Must be called on the SPICE event-loop
 * thread.
 *
 * @param client
 *     The guac_client associated with the SPICE connection.
 */
static void guac_spice_resend_if_windows_changed(guac_client* client) {

    guac_spice_client* spice_client = (guac_spice_client*) client->data;

    /* Without a display channel, this must wait until there is one again */
    if (spice_client->windows_changed && spice_client->display_channel != NULL) {
        spice_client->windows_changed = false;
        guac_spice_display_resend(client);
    }

}

/**
 * Applies the currently requested monitor layout to the guest as a single
 * monitors config. Invoked from the debounced timer scheduled by
 * guac_spice_resize_try(); runs on the SPICE event-loop thread.
 *
 * @param data
 *     The guac_client associated with the SPICE connection.
 *
 * @return
 *     Always G_SOURCE_REMOVE, so the one-shot timer is not rescheduled
 *     automatically.
 */
static gboolean guac_spice_resize_flush(gpointer data) {

    guac_client* client = (guac_client*) data;
    guac_spice_client* spice_client = (guac_spice_client*) client->data;

    /* The scheduled timer has now fired and is no longer pending */
    spice_client->resize_timer_source = 0;

    /*
     * Skip if the resize was already handled or the guest is no longer ready;
     * a subsequent resize request will reschedule once readiness returns.
     */
    if (!spice_client->resize_pending
            || spice_client->main_channel == NULL
            || !spice_client->resize_agent_ready
            || !spice_client->resize_display_ready) {
        guac_spice_resend_if_windows_changed(client);
        return G_SOURCE_REMOVE;
    }

    /* Enable and position every active monitor */
    for (int i = 0; i < spice_client->monitors_count; i++) {
        guac_spice_monitor* monitor = &spice_client->monitors[i];
        spice_main_channel_update_display_enabled(spice_client->main_channel,
                i, TRUE, FALSE);
        spice_main_channel_update_display(spice_client->main_channel, i,
                monitor->left_offset, monitor->top_offset,
                monitor->width, monitor->height, FALSE);
        guac_client_log(client, GUAC_LOG_DEBUG,
                "resize_try: sending monitor %d -> +%d+%d %dx%d",
                i, monitor->left_offset, monitor->top_offset,
                monitor->width, monitor->height);
    }

    /*
     * Disable any monitors that were previously enabled but have since been
     * removed
     */
    for (int i = spice_client->monitors_count;
            i < spice_client->resize_monitors_pushed; i++)
        spice_main_channel_update_display_enabled(spice_client->main_channel,
                i, FALSE, FALSE);

    /*
     * Push the whole layout to the guest agent in a single, explicit monitors
     * config (rather than via update_display's debounced timer) so every
     * resize is delivered deterministically.
     */
    spice_main_channel_send_monitor_config(spice_client->main_channel);

    spice_client->resize_monitors_pushed = spice_client->monitors_count;
    spice_client->resize_pending = 0;
    guac_client_log(client, GUAC_LOG_DEBUG,
            "Sent guest display config: %d monitor(s)",
            spice_client->monitors_count);

    guac_spice_resend_if_windows_changed(client);

    return G_SOURCE_REMOVE;

}

void guac_spice_resize_try(guac_client* client) {

    guac_spice_client* spice_client = (guac_spice_client*) client->data;

    /* Nothing to do unless a resize is queued */
    if (!spice_client->resize_pending)
        return;

    /*
     * Wait until the guest is ready to receive a monitors config: the main
     * channel must be up, the agent connected and advertising monitors-config
     * support, and the display's primary surface created. spice-gtk silently
     * drops a monitors config sent before these conditions hold.
     */
    if (spice_client->main_channel == NULL
            || !spice_client->resize_agent_ready
            || !spice_client->resize_display_ready)
        return;

    /*
     * Coalesce: if a flush is already scheduled, the latest monitor layout
     * will be picked up when it fires, so there is no need to schedule
     * another.
     */
    if (spice_client->resize_timer_source != 0)
        return;

    /*
     * Schedule the debounced flush on the SPICE event-loop's private main
     * context (the same context that drives all channel I/O)
     */
    GSource* source = g_timeout_source_new(GUAC_SPICE_RESIZE_DEBOUNCE_MS);
    g_source_set_callback(source, guac_spice_resize_flush, client, NULL);
    spice_client->resize_timer_source =
            g_source_attach(source, spice_client->main_context);
    g_source_unref(source);

}

/**
 * Re-evaluates whether the SPICE agent can drive a display resize (connected and
 * advertising monitors-config support) and flushes any queued resize. The
 * monitors-config capability is announced shortly after the agent connects, so
 * this is invoked both on agent connection and on subsequent agent updates.
 *
 * @param channel
 *     The SPICE main channel whose agent state should be examined.
 *
 * @param client
 *     The guac_client associated with the SPICE connection.
 */
static void guac_spice_resize_set_agent_ready(SpiceMainChannel* channel,
        guac_client* client) {

    guac_spice_client* spice_client = (guac_spice_client*) client->data;

    gboolean connected = FALSE;
    g_object_get(channel, "agent-connected", &connected, NULL);

    int ready = (connected
            && spice_main_channel_agent_test_capability(channel,
                    VD_AGENT_CAP_MONITORS_CONFIG));

    /* Log only on a change to avoid noise from repeated agent updates */
    if (ready != spice_client->resize_agent_ready)
        guac_client_log(client, GUAC_LOG_DEBUG,
                "SPICE agent monitors-config resize %s",
                ready ? "available" : "unavailable");

    spice_client->resize_agent_ready = ready;
    spice_client->agent_connected = connected;

    /* A resize may have been queued before the agent became ready */
    guac_spice_resize_try(client);

}

void guac_spice_resize_agent_update(SpiceMainChannel* channel, GParamSpec* pspec,
        guac_client* client) {
    guac_spice_resize_set_agent_ready(channel, client);
}

void guac_spice_resize_agent_updated(SpiceMainChannel* channel,
        guac_client* client) {
    guac_spice_resize_set_agent_ready(channel, client);
}

/**
 * Returns whether the bounding rectangle of the current monitor layout fits
 * within the largest surface guacd can display. Each monitor is individually
 * limited to GUAC_DISPLAY_MAX_WIDTH x GUAC_DISPLAY_MAX_HEIGHT, but the guest
 * combines all monitors into a single primary surface, which is subject to the
 * same limit: a layout whose monitors are each acceptable can still produce a
 * surface that cannot be rendered.
 *
 * @param spice_client
 *     The SPICE client whose monitor layout should be checked. The monitors
 *     must already have been arranged with guac_spice_arrange_monitors().
 *
 * @return
 *     Non-zero if the combined layout fits, zero otherwise.
 */
static int guac_spice_monitors_fit(const guac_spice_client* spice_client) {

    int row_width = 0, max_right = 0, max_bottom = 0;

    for (int i = 0; i < spice_client->monitors_count; i++) {

        const guac_spice_monitor* monitor = &spice_client->monitors[i];
        int right  = monitor->left_offset + monitor->width;
        int bottom = monitor->top_offset + monitor->height;

        if (right > max_right)   max_right = right;
        if (bottom > max_bottom) max_bottom = bottom;
        row_width += monitor->width;

    }

    /*
     * The guest may ignore the requested positions and place all monitors in
     * a single row, so that must fit as well
     */
    return max_right <= GUAC_DISPLAY_MAX_WIDTH
        && max_bottom <= GUAC_DISPLAY_MAX_HEIGHT
        && row_width <= GUAC_DISPLAY_MAX_WIDTH;

}

/**
 * Handler which, on the SPICE event-loop thread, applies a queued per-monitor
 * resize request to the monitor set and attempts to send the resulting
 * monitors config (subject to guest readiness).
 *
 * @param call
 *     The deferred call whose client member is the guac_client, and whose
 *     args[0] through args[4] are the requested width and height in pixels,
 *     the monitor's x_position, and its top and left offsets (the latter being
 *     INT_MIN if not known). A non-positive width or height closes the
 *     secondary monitor at x_position.
 */
static void guac_spice_do_queue_resize(guac_spice_deferred_call* call) {

    guac_client* client = call->client;
    guac_spice_client* spice_client = (guac_spice_client*) client->data;

    int width      = (int) call->args[0];
    int height     = (int) call->args[1];
    int x_position = (int) call->args[2];
    int top_offset = (int) call->args[3];
    int left_offset = (int) call->args[4];

    /*
     * Number of monitors permitted (primary plus the configured secondaries),
     * capped at the number of heads guacd supports
     */
    int max_monitors = spice_client->settings->max_secondary_monitors + 1;
    if (max_monitors > GUAC_SPICE_MAX_MONITORS)
        max_monitors = GUAC_SPICE_MAX_MONITORS;

    /* A positive size adds or updates the monitor at x_position */
    if (width > 0 && height > 0) {

        /*
         * Ignore out-of-range or disallowed indexes, and refuse to create a
         * gap in the (contiguous) monitor layout
         */
        if (x_position < 0 || x_position >= max_monitors
                || x_position > spice_client->monitors_count)
            return;

        /*
         * Limit the dimensions provided by the client, so that no calculation
         * with them can overflow regardless of how many monitors are active
         */
        if (width > GUAC_DISPLAY_MAX_WIDTH)
            width = GUAC_DISPLAY_MAX_WIDTH;

        if (height > GUAC_DISPLAY_MAX_HEIGHT)
            height = GUAC_DISPLAY_MAX_HEIGHT;

        /*
         * Limit the offsets for the same reason. Monitors are always placed
         * next to each other, so larger offsets have no use.
         */
        if (top_offset > GUAC_DISPLAY_MAX_HEIGHT)
            top_offset = GUAC_DISPLAY_MAX_HEIGHT;
        else if (top_offset < -GUAC_DISPLAY_MAX_HEIGHT)
            top_offset = -GUAC_DISPLAY_MAX_HEIGHT;

        /* The left offset is INT_MIN if the client did not provide one */
        if (left_offset != INT_MIN) {
            if (left_offset > GUAC_DISPLAY_MAX_WIDTH)
                left_offset = GUAC_DISPLAY_MAX_WIDTH;
            else if (left_offset < -GUAC_DISPLAY_MAX_WIDTH)
                left_offset = -GUAC_DISPLAY_MAX_WIDTH;
        }

        /* All offsets are relative to the primary monitor */
        if (x_position == 0) {
            top_offset = 0;
            left_offset = 0;
        }

        /* Keep the previous state, in case the new layout does not fit */
        guac_spice_monitor previous = spice_client->monitors[x_position];
        int previous_count = spice_client->monitors_count;

        guac_spice_monitor* monitor = &spice_client->monitors[x_position];
        monitor->width          = width;
        monitor->height         = height;
        monitor->requested_top  = top_offset;
        monitor->requested_left = left_offset;

        /* Grow the active monitor count if this request adds a new monitor */
        if (x_position == spice_client->monitors_count)
            spice_client->monitors_count = x_position + 1;

        guac_spice_arrange_monitors(spice_client);

        /*
         * Refuse a request whose resulting layout would be larger than the
         * surface guacd can display, keeping the layout as it was
         */
        if (!guac_spice_monitors_fit(spice_client)) {
            spice_client->monitors[x_position] = previous;
            spice_client->monitors_count = previous_count;
            guac_spice_arrange_monitors(spice_client);
            guac_client_log(client, GUAC_LOG_WARNING, "Ignoring request to "
                    "size monitor %i to %ix%i: the combined monitor layout "
                    "would exceed the largest supported display size of "
                    "%ix%i.", x_position, width, height,
                    GUAC_DISPLAY_MAX_WIDTH, GUAC_DISPLAY_MAX_HEIGHT);
            return;
        }

        if (spice_client->monitors_count != previous_count)
            spice_client->windows_changed = true;

    }

    /*
     * A non-positive size closes the secondary monitor at x_position, shifting
     * any monitors to its right down to keep the layout contiguous. The
     * primary monitor (index 0) cannot be closed.
     */
    else {

        if (x_position <= 0 || x_position >= spice_client->monitors_count)
            return;

        for (int i = x_position; i < spice_client->monitors_count - 1; i++)
            spice_client->monitors[i] = spice_client->monitors[i + 1];

        spice_client->monitors_count--;
        spice_client->windows_changed = true;

    }

    guac_spice_arrange_monitors(spice_client);

    spice_client->resize_pending = 1;
    guac_spice_resize_try(client);

    /*
     * If the guest cannot be resized for now, nothing else will send a new
     * window the contents of its region
     */
    if (spice_client->resize_timer_source == 0)
        guac_spice_resend_if_windows_changed(client);

}

int guac_spice_user_size_handler(guac_user* user, int width, int height,
        int x_position, int top_offset, int left_offset) {

    guac_client* client = user->client;
    guac_spice_client* spice_client = (guac_spice_client*) client->data;

    /* Ignore if the main channel is not yet ready */
    if (spice_client->main_channel == NULL)
        return 0;

    /*
     * SPICE guests generally require the display width to be a multiple of 8. A
     * non-positive size is a monitor-close request and is passed through
     * unchanged.
     */
    if (width > 0)
        width &= ~0x7;

    /*
     * Queue the resize on the SPICE event-loop thread; spice-gtk channel
     * functions must not be called from user threads (see guac_spice_defer_call).
     * The actual send is gated on guest readiness within guac_spice_resize_try.
     */
    guac_spice_deferred_call* call = g_new0(guac_spice_deferred_call, 1);
    call->handler = guac_spice_do_queue_resize;
    call->client = client;
    call->args[0] = (unsigned int) width;
    call->args[1] = (unsigned int) height;
    call->args[2] = (unsigned int) x_position;
    call->args[3] = (unsigned int) top_offset;
    call->args[4] = (unsigned int) left_offset;
    guac_spice_defer_call(call);

    return 0;

}
