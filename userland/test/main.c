#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "pantilt-mount-ioctl.h"
#include "pantilt_message.h"

static void print_state(int fd)
{
	struct pantilt_state state = {0};

	if (ioctl(fd, PANTILT_GET_STATE, &state) < 0)
	{
		perror("PANTILT_GET_STATE");
		return;
	}

	printf("pan = %d, tilt = %d\n", state.pan_cdeg, state.tilt_cdeg);
	printf("time = %u ms, seq = %u\n", state.timestamp_ms, state.sequence);

	if (state.status & PT_STATUS_ENABLED)
	{
		printf("enabled\n");
	}
	else
	{
		printf("disabled\n");
	}
}

static void watch(int fd, int records)
{
	pt_tel_t tel;
	int i;

	for (i = 0; i < records; i++)
	{
		if (read(fd, &tel, sizeof(tel)) != sizeof(tel))
		{
			perror("read");
			return;
		}

		printf("seq = %u, pan = %d, tilt = %d\n",
		       tel.header.sequence, tel.pan_cdeg, tel.tilt_cdeg);
	}
}

int main(void)
{
	struct pantilt_pos pos = { .pan_cdeg = 10000, .tilt_cdeg = 16000 };
	struct pantilt_speed speed = { .pan_step_cdeg = 100, .tilt_step_cdeg = 100 };
	int fd = open("/dev/pantilt-mount", O_RDWR);

	if (fd < 0)
	{
		perror("open");
		return 1;
	}

	if (ioctl(fd, PANTILT_ENABLE) < 0)
		perror("PANTILT_ENABLE");

	watch(fd, 100);
	print_state(fd);

	if (ioctl(fd, PANTILT_SET_SPEED, &speed) < 0)
		perror("PANTILT_SET_SPEED");

	if (ioctl(fd, PANTILT_SET_POS, &pos) < 0)
		perror("PANTILT_SET_POS");

	watch(fd, 100);
	print_state(fd);

	if (ioctl(fd, PANTILT_HOME) < 0)
		perror("PANTILT_HOME");

	watch(fd, 100);
	print_state(fd);

	if (ioctl(fd, PANTILT_DISABLE) < 0)
		perror("PANTILT_DISABLE");

	usleep(100 * 1000);	/* let the next telemetry arrive */
	print_state(fd);

	close(fd);
	return 0;
}