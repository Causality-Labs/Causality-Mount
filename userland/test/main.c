// pantilt-test: simple read/write tests for /dev/pantilt_mount
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

#include "pantilt-mount-ioctl.h"
#include "pantilt.h"

#define DEVICE_PATH "/dev/pantilt-mount"

static char send_buf[] = "hello world";

// test 1: write, then read it all back
static void test_write_then_read(int fd)
{
	char recv_buf[32] = {0};
	ssize_t r;

	r = write(fd, send_buf, strlen(send_buf));
	if (r < 0)
	{
		perror("write failed");
	}
	else
	{
		printf("wrote: \"%s\", bytes = %zd\n", send_buf, r);
	}

	r = read(fd, recv_buf, sizeof(recv_buf) - 1);
	if (r < 0)
	{
		perror("read failed");
	}
	else
	{
		printf("read back: \"%s\", bytes = %zd\n", recv_buf, r);
	}
}

// test 2: write, then read only part of it, then read the rest
static void test_partial_read(int fd)
{
	char recv_buf[32] = {0};
	ssize_t r;

	r = write(fd, send_buf, strlen(send_buf));
	if (r < 0)
	{
		perror("write failed");
	}
	else
	{
		printf("wrote: \"%s\", bytes = %zd\n", send_buf, r);
	}

	memset(recv_buf, 0, sizeof(recv_buf));
	r = read(fd, recv_buf, 5);
	if (r < 0)
	{
		perror("partial read failed");
	}
	else
	{
		printf("partial read: \"%s\", bytes = %zd\n", recv_buf, r);
	}

	memset(recv_buf, 0, sizeof(recv_buf));
	r = read(fd, recv_buf, sizeof(recv_buf) - 1);
	if (r < 0)
	{
		perror("read rest failed");
	}
	else
	{
		printf("read rest: \"%s\", bytes = %zd\n", recv_buf, r);
	}
}

// test 3: poll on an empty fifo, wait up to 10 seconds for data
static void test_poll_wait_for_data(int fd)
{
	char recv_buf[32] = {0};
	struct pollfd pfd;
	ssize_t r;

	pfd.fd = fd;
	pfd.events = POLLIN;

	printf("polling, run: echo hi > %s\n", DEVICE_PATH);
	r = poll(&pfd, 1, 10000);
	if (r < 0)
	{
		perror("poll failed");
	}
	else if (r == 0)
	{
		printf("poll timed out, no data\n");
	}
	else
	{
		printf("poll woke up, data is ready\n");

		r = read(fd, recv_buf, sizeof(recv_buf) - 1);
		printf("read: \"%s\", bytes = %zd\n", recv_buf, r);
	}
}

// test 4: write first, then poll should return straight away
static void test_poll_data_ready(int fd)
{
	char recv_buf[32] = {0};
	struct pollfd pfd;
	ssize_t r;

	pfd.fd = fd;
	pfd.events = POLLIN;

	r = write(fd, send_buf, strlen(send_buf));
	if (r < 0)
	{
		perror("write failed");
	}

	r = poll(&pfd, 1, 10000);
	if (r > 0)
	{
		printf("poll returned immediately, data is ready\n");
	}

	r = read(fd, recv_buf, sizeof(recv_buf) - 1);
	if (r < 0)
	{
		perror("read failed");
	}
}

// test 5: read on an empty fifo blocks until another process writes
static void test_blocking_read(int fd)
{
	char recv_buf[32] = {0};
	time_t start;
	ssize_t r;
	pid_t pid;

	pid = fork();
	if (pid == 0)
	{
		// child: wait 2 seconds, then write
		sleep(2);
		r = write(fd, send_buf, strlen(send_buf));
		if (r < 0)
		{
			perror("child write failed");
			_exit(1);
		}
		_exit(0);
	}

	// parent: fifo is empty, so this read should block about 2 seconds
	printf("reading, should block for about 2 seconds...\n");
	start = time(NULL);
	r = read(fd, recv_buf, sizeof(recv_buf) - 1);
	if (r < 0)
	{
		perror("blocking read failed");
	}
	else
	{
		printf("read unblocked after %ld s: \"%s\", bytes = %zd\n",
		       (long)(time(NULL) - start), recv_buf, r);
	}

	waitpid(pid, NULL, 0);
}

// test 6: read with O_NONBLOCK on an empty fifo returns EAGAIN
static void test_nonblocking_read(void)
{
	char recv_buf[32] = {0};
	ssize_t r;

	int fd = open(DEVICE_PATH, O_RDWR | O_NONBLOCK);
	if (fd < 0)
	{
		perror("open nonblock");
		return;
	}

	r = read(fd, recv_buf, sizeof(recv_buf) - 1);
	if (r < 0 && errno == EAGAIN)
	{
		printf("nonblocking read returned EAGAIN, as expected\n");
	}
	else
	{
		printf("nonblocking read did not return EAGAIN, r = %zd\n", r);
	}

	close(fd);
}

// test 7: ioctl set a position, then get it back
static void test_ioctl_position(int fd)
{
	struct pantilt_pos pos;
	struct pantilt_state state;

	pos.pan_cdeg = 90;
	pos.tilt_cdeg = 45;
	if (ioctl(fd, PANTILT_SET_POS, &pos) < 0)
	{
		perror("PANTILT_SET_POS failed");
	}
	else
	{
		printf("set position: pan = %d, tilt = %d\n", pos.pan_cdeg, pos.tilt_cdeg);
	}

	if (ioctl(fd, PANTILT_GET_STATE, &state) < 0)
	{
		perror("PANTILT_GET_STATE failed");
	}
	else
	{
		printf("got position: pan = %d, tilt = %d\n", state.pan_cdeg, state.tilt_cdeg);
	}
}

// ioctl helpers: one per command, return 0 on success or -1 on error
static int ioctl_enable(int fd)
{
	if (ioctl(fd, PANTILT_ENABLE) < 0)
	{
		perror("PANTILT_ENABLE failed");
		return -1;
	}

	printf("enabled\n");
	return 0;
}

static int ioctl_disable(int fd)
{
	if (ioctl(fd, PANTILT_DISABLE) < 0)
	{
		perror("PANTILT_DISABLE failed");
		return -1;
	}

	printf("disabled\n");
	return 0;
}

static int ioctl_home(int fd)
{
	if (ioctl(fd, PANTILT_HOME) < 0)
	{
		perror("PANTILT_HOME failed");
		return -1;
	}

	return 0;
}

static int ioctl_set_pos(int fd, int32_t pan_cdeg, int32_t tilt_cdeg)
{
	struct pantilt_pos pos = { .pan_cdeg = pan_cdeg, .tilt_cdeg = tilt_cdeg };

	if (ioctl(fd, PANTILT_SET_POS, &pos) < 0)
	{
		perror("PANTILT_SET_POS failed");
		return -1;
	}

	return 0;
}

static int ioctl_get_state(int fd, struct pantilt_state *state)
{
	if (ioctl(fd, PANTILT_GET_STATE, state) < 0)
	{
		perror("PANTILT_GET_STATE failed");
		return -1;
	}

	return 0;
}

// test 8: enable, move, home, check position is back at 0, disable
static void test_ioctl_enable_home(int fd)
{
	struct pantilt_state state;

	ioctl_enable(fd);
	ioctl_set_pos(fd, 30, 60);
	ioctl_home(fd);

	if (ioctl_get_state(fd, &state) == 0)
	{
		printf("after home: pan = %d, tilt = %d\n", state.pan_cdeg, state.tilt_cdeg);
	}

	ioctl_disable(fd);
}

// test 9: the same kind of position calls, but through libpantilt
static void test_library(void)
{
	int32_t pan = 0;
	int32_t tilt = 0;

	pantilt_t *pt = pantilt_open(DEVICE_PATH);
	if (pt == NULL)
	{
		perror("pantilt_open failed");
		return;
	}

	if (pantilt_enable(pt) < 0)
	{
		perror("pantilt_enable failed");
	}

	if (pantilt_set_position(pt, 20, 10) < 0)
	{
		perror("pantilt_set_position failed");
	}

	if (pantilt_get_position(pt, &pan, &tilt) < 0)
	{
		perror("pantilt_get_position failed");
	}
	else
	{
		printf("library position: pan = %d, tilt = %d\n", pan, tilt);
	}

	if (pantilt_home(pt) < 0)
	{
		perror("pantilt_home failed");
	}

	if (pantilt_disable(pt) < 0)
	{
		perror("pantilt_disable failed");
	}

	pantilt_close(pt);
}

int main(void)
{
	int fd = open(DEVICE_PATH, O_RDWR);
	if (fd < 0)
	{
		perror("open");
		return 1;
	}

	printf("opened %s, fd = %d\n", DEVICE_PATH, fd);

	test_write_then_read(fd);
	test_partial_read(fd);
	test_poll_wait_for_data(fd);
	test_poll_data_ready(fd);
	// test_blocking_read(fd);
	test_nonblocking_read();
	test_ioctl_position(fd);
	test_ioctl_enable_home(fd);
	test_library();

	close(fd);
	return 0;
}
