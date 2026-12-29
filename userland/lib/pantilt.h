/**
 * @file pantilt.h
 * @brief Control the pan-tilt mount from userspace.
 *
 * Angles are in centidegrees: 9000 is 90 degrees.
 *
 * Success means the command was sent, not that the mount has finished moving,
 * except for pantilt_wait_position() and pantilt_move_and_wait().
 */

#ifndef PANTILT_H
#define PANTILT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Device opened when pantilt_open() is given NULL. */
#define PANTILT_DEFAULT_DEVICE "/dev/pantilt-mount"

/** Handle to an open mount. */
typedef struct pantilt pantilt_t;

/** State reported by the mount. */
typedef struct
{
	int32_t pan_cdeg;      /**< Commanded pan angle, not measured. */
	int32_t tilt_cdeg;     /**< Commanded tilt angle, not measured. */
	uint32_t timestamp_ms; /**< Time since the M7 started. */
	uint16_t sequence;     /**< Goes up by 1 per update, wraps to 0 after 65535. */
	bool enabled;          /**< True if the servos are powered. */
} pantilt_state_t;

/**
 * @brief Open the mount.
 *
 * @param path Device to open, or NULL for PANTILT_DEFAULT_DEVICE.
 * @return Handle to the mount, or NULL with errno set on error.
 */
pantilt_t *pantilt_open(const char *path);

/**
 * @brief Close the mount and free the handle.
 *
 * Does not disable the servos.
 *
 * @param pt Handle to close. NULL is allowed and does nothing.
 */
void pantilt_close(pantilt_t *pt);

/**
 * @brief Power the servos. Needed before the mount will move.
 *
 * @param pt Handle from pantilt_open().
 * @return 0 on success, or -1 with errno set.
 */
int pantilt_enable(pantilt_t *pt);

/**
 * @brief Stop and cut power to the servos.
 *
 * The mount no longer holds its position.
 *
 * @param pt Handle from pantilt_open().
 * @return 0 on success, or -1 with errno set.
 */
int pantilt_disable(pantilt_t *pt);

/**
 * @brief Move to the home position.
 *
 * @note Ignored while the mount is disabled, but still returns 0.
 *
 * @param pt Handle from pantilt_open().
 * @return 0 on success, or -1 with errno set.
 */
int pantilt_home(pantilt_t *pt);

/**
 * @brief Move to a position.
 *
 * Out-of-range angles go to the nearest limit.
 *
 * @note Ignored while the mount is disabled, but still returns 0.
 *
 * @param pt   Handle from pantilt_open().
 * @param pan  Pan angle in centidegrees.
 * @param tilt Tilt angle in centidegrees.
 * @return 0 on success, or -1 with errno set.
 */
int pantilt_set_position(pantilt_t *pt, int32_t pan, int32_t tilt);

/**
 * @brief Set how fast each axis moves.
 *
 * Speed is centidegrees per 20 ms, from 1 to 150. The default is 75, about
 * 37.5 degrees per second. It lasts until the M7 restarts.
 *
 * @param pt        Handle from pantilt_open().
 * @param pan_step  Pan speed.
 * @param tilt_step Tilt speed.
 * @return 0 on success, or -1 with errno set. EINVAL means out of range.
 */
int pantilt_set_speed(pantilt_t *pt, int32_t pan_step, int32_t tilt_step);

/**
 * @brief Get the current position.
 *
 * @param pt        Handle from pantilt_open().
 * @param[out] pan  Pan angle in centidegrees.
 * @param[out] tilt Tilt angle in centidegrees.
 * @return 0 on success, or -1 with errno set. ENODATA means the mount has not
 *         reported yet.
 */
int pantilt_get_latest_position(pantilt_t *pt, int32_t *pan, int32_t *tilt);

/**
 * @brief Get the current state.
 *
 * @param pt         Handle from pantilt_open().
 * @param[out] state Filled with the current state.
 * @return 0 on success, or -1 with errno set. ENODATA means the mount has not
 *         reported yet.
 */
int pantilt_get_latest_state(pantilt_t *pt, pantilt_state_t *state);

/**
 * @brief Get the next state from the queue, oldest first.
 *
 * The mount adds 50 states per second. Waits if the queue is empty.
 *
 * @note The queue is shared, so only one program should read it at a time.
 *
 * @param pt         Handle from pantilt_open().
 * @param[out] state Filled with the next state.
 * @param timeout_ms Longest time to wait, or -1 to wait forever.
 * @return 0 on success, or -1 with errno set. ETIMEDOUT means nothing arrived
 *         in time.
 */
int pantilt_get_queued_state(pantilt_t *pt, pantilt_state_t *state, int timeout_ms);

/**
 * @brief Wait until the mount reaches a position. Does not move it.
 *
 * Reached means the commanded angle matches. The servos are not measured, so
 * they may lag slightly.
 *
 * @note Out-of-range angles are never reached.
 *
 * @param pt         Handle from pantilt_open().
 * @param pan        Pan angle in centidegrees.
 * @param tilt       Tilt angle in centidegrees.
 * @param timeout_ms Longest time to wait, or -1 to wait forever.
 * @return 0 on success, or -1 with errno set. ETIMEDOUT means it was not
 *         reached in time, EPERM means the mount is disabled, ENODATA means the
 *         mount has not reported yet.
 */
int pantilt_wait_position(pantilt_t *pt, int32_t pan, int32_t tilt, int timeout_ms);

/**
 * @brief Move to a position and wait until the mount reaches it.
 *
 * Same as pantilt_set_position() then pantilt_wait_position().
 *
 * @note The mount keeps moving if the wait times out.
 *
 * @param pt         Handle from pantilt_open().
 * @param pan        Pan angle in centidegrees.
 * @param tilt       Tilt angle in centidegrees.
 * @param timeout_ms Longest time to wait, or -1 to wait forever.
 * @return 0 on success, or -1 with errno set as for pantilt_wait_position().
 */
int pantilt_move_and_wait(pantilt_t *pt, int32_t pan, int32_t tilt, int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* PANTILT_H */
