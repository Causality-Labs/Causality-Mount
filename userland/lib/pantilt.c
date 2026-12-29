#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "pantilt-mount-ioctl.h"
#include "pantilt.h"
#include "pantilt_message.h"

#define WAIT_POLL_US (20 * 1000)
// The reported state can lag just after pantilt_enable()
#define WAIT_ENABLE_GRACE_MS 100

struct pantilt
{
	int fd;
};

static int64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

pantilt_t *pantilt_open(const char *path)
{
	pantilt_t *pt;

	if (path == NULL)
	{
		path = PANTILT_DEFAULT_DEVICE;
	}

	pt = malloc(sizeof(struct pantilt));
	if (pt == NULL)
	{
		return NULL;
	}

	pt->fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (pt->fd < 0)
	{
		int err = errno;

		free(pt);
		errno = err;
		return NULL;
	}

	return pt;
}

void pantilt_close(pantilt_t *pt)
{
	if (pt == NULL)
	{
		return;
	}

	close(pt->fd);
	free(pt);
}

int pantilt_enable(pantilt_t *pt)
{
	if (pt == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	return ioctl(pt->fd, PANTILT_ENABLE);
}

int pantilt_disable(pantilt_t *pt)
{
	if (pt == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	return ioctl(pt->fd, PANTILT_DISABLE);
}

int pantilt_home(pantilt_t *pt)
{
	if (pt == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	return ioctl(pt->fd, PANTILT_HOME);
}

int pantilt_set_position(pantilt_t *pt, int32_t pan, int32_t tilt)
{
	struct pantilt_pos pos;

	if (pt == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	pos.pan_cdeg = pan;
	pos.tilt_cdeg = tilt;

	return ioctl(pt->fd, PANTILT_SET_POS, &pos);
}

int pantilt_set_speed(pantilt_t *pt, int32_t pan_step, int32_t tilt_step)
{
	struct pantilt_speed speed;

	if (pt == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	speed.pan_step_cdeg = pan_step;
	speed.tilt_step_cdeg = tilt_step;

	return ioctl(pt->fd, PANTILT_SET_SPEED, &speed);
}

int pantilt_get_latest_position(pantilt_t *pt, int32_t *pan, int32_t *tilt)
{
	pantilt_state_t state;

	if (pan == NULL || tilt == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	if (pantilt_get_latest_state(pt, &state) < 0)
	{
		return -1;
	}

	*pan = state.pan_cdeg;
	*tilt = state.tilt_cdeg;
	return 0;
}

int pantilt_get_latest_state(pantilt_t *pt, pantilt_state_t *state)
{
	struct pantilt_state latest;

	if (pt == NULL || state == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	if (ioctl(pt->fd, PANTILT_GET_STATE, &latest) < 0)
	{
		return -1;
	}

	state->pan_cdeg = latest.pan_cdeg;
	state->tilt_cdeg = latest.tilt_cdeg;
	state->timestamp_ms = latest.timestamp_ms;
	state->sequence = latest.sequence;
	state->enabled = (latest.status & PT_STATUS_ENABLED) != 0;
	return 0;
}

int pantilt_get_queued_state(pantilt_t *pt, pantilt_state_t *state, int timeout_ms)
{
	struct pollfd pfd;
	pt_tel_t tel;
	ssize_t bytes;
	int ready;

	if (pt == NULL || state == NULL)
	{
		errno = EINVAL;
		return -1;
	}

	pfd.fd = pt->fd;
	pfd.events = POLLIN;

	ready = poll(&pfd, 1, timeout_ms);
	if (ready < 0)
	{
		return -1;
	}

	if (ready == 0)
	{
		errno = ETIMEDOUT;
		return -1;
	}

	bytes = read(pt->fd, &tel, sizeof(tel));
	if (bytes < 0)
	{
		return -1;
	}

	if (bytes != sizeof(tel))
	{
		errno = EIO;
		return -1;
	}

	state->pan_cdeg = tel.pan_cdeg;
	state->tilt_cdeg = tel.tilt_cdeg;
	state->timestamp_ms = tel.timestamp_ms;
	state->sequence = tel.header.sequence;
	state->enabled = (tel.status & PT_STATUS_ENABLED) != 0;
	return 0;
}

int pantilt_wait_position(pantilt_t *pt, int32_t pan, int32_t tilt, int timeout_ms)
{
	pantilt_state_t state;
	int64_t start = now_ms();
	int64_t elapsed;

	while (1)
	{
		if (pantilt_get_latest_state(pt, &state) < 0)
		{
			return -1;
		}

		if (state.enabled && state.pan_cdeg == pan && state.tilt_cdeg == tilt)
		{
			return 0;
		}

		elapsed = now_ms() - start;

		if (!state.enabled && elapsed >= WAIT_ENABLE_GRACE_MS)
		{
			errno = EPERM;
			return -1;
		}

		if (timeout_ms >= 0 && elapsed >= timeout_ms)
		{
			errno = ETIMEDOUT;
			return -1;
		}

		usleep(WAIT_POLL_US);
	}
}

int pantilt_move_and_wait(pantilt_t *pt, int32_t pan, int32_t tilt, int timeout_ms)
{
	if (pantilt_set_position(pt, pan, tilt) < 0)
	{
		return -1;
	}

	return pantilt_wait_position(pt, pan, tilt, timeout_ms);
}
