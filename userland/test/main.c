// pantilt-test: tests for libpantilt, needs /dev/pantilt-mount
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "pantilt.h"

// must match the mount config in firmware/main.c
#define HOME_PAN 9000
#define HOME_TILT 16500
#define DEFAULT_SPEED 75

// Compare the latest state with what we expect. Returns 0 if it matches
static int check_enabled(pantilt_t *pt, bool expected)
{
	pantilt_state_t state;

	if (pantilt_get_latest_state(pt, &state) < 0)
	{
		perror("FAIL: get latest state");
		return 1;
	}

	if (state.enabled != expected)
	{
		printf("FAIL: enabled is %d, expected %d\n", state.enabled, expected);
		return 1;
	}

	return 0;
}

static int check_position(pantilt_t *pt, int32_t expected_pan, int32_t expected_tilt)
{
	int32_t pan;
	int32_t tilt;

	if (pantilt_get_latest_position(pt, &pan, &tilt) < 0)
	{
		perror("FAIL: get latest position");
		return 1;
	}

	if (pan != expected_pan || tilt != expected_tilt)
	{
		printf("FAIL: at pan = %d, tilt = %d, expected pan = %d, tilt = %d\n",
		       pan, tilt, expected_pan, expected_tilt);
		return 1;
	}

	return 0;
}

// test 1: open the default device, then close it
static int test_open_close(void)
{
	pantilt_t *pt = pantilt_open(NULL);

	if (pt == NULL)
	{
		perror("FAIL: open default device");
		return 1;
	}

	pantilt_close(pt);
	printf("PASS: open and close default device\n");
	return 0;
}

// test 2: opening a device that does not exist fails with ENOENT
static int test_open_bad_path(void)
{
	pantilt_t *pt = pantilt_open("/dev/does-not-exist");

	if (pt != NULL)
	{
		printf("FAIL: opened a device that does not exist\n");
		pantilt_close(pt);
		return 1;
	}

	if (errno != ENOENT)
	{
		perror("FAIL: open bad path gave the wrong error");
		return 1;
	}

	printf("PASS: open bad path fails with ENOENT\n");
	return 0;
}

// test 3: closing NULL does nothing
static int test_close_null(void)
{
	pantilt_close(NULL);
	printf("PASS: close NULL\n");
	return 0;
}

// test 4: enable the servos, hold for a second, then disable them
static int test_enable_disable(void)
{
	int failed = 0;
	pantilt_t *pt = pantilt_open(NULL);

	if (pt == NULL)
	{
		perror("FAIL: open for enable/disable");
		return 1;
	}

	if (pantilt_enable(pt) < 0)
	{
		perror("FAIL: enable");
		failed = 1;
	}

	sleep(1);
	failed |= check_enabled(pt, true);

	// always try to disable, even if enable failed
	if (pantilt_disable(pt) < 0)
	{
		perror("FAIL: disable");
		failed = 1;
	}

	// wait for the next update to arrive
	usleep(100 * 1000);
	failed |= check_enabled(pt, false);

	if (failed == 0)
	{
		printf("PASS: enable and disable\n");
	}

	pantilt_close(pt);
	return failed;
}

// test 5: enable, move away, go home, then disable
static int test_move_home(void)
{
	int failed = 0;
	pantilt_t *pt = pantilt_open(NULL);

	if (pt == NULL)
	{
		perror("FAIL: open for move and home");
		return 1;
	}

	if (pantilt_enable(pt) < 0)
	{
		perror("FAIL: enable before move");
		failed = 1;
	}

	// pan 100 degrees, tilt 160 degrees
	if (pantilt_set_position(pt, 10000, 16000) < 0)
	{
		perror("FAIL: set position");
		failed = 1;
	}

	// give the mount time to get there
	sleep(2);
	failed |= check_position(pt, 10000, 16000);

	if (pantilt_home(pt) < 0)
	{
		perror("FAIL: home");
		failed = 1;
	}

	sleep(2);
	failed |= check_position(pt, HOME_PAN, HOME_TILT);

	if (pantilt_disable(pt) < 0)
	{
		perror("FAIL: disable after home");
		failed = 1;
	}

	if (failed == 0)
	{
		printf("PASS: move and home\n");
	}

	pantilt_close(pt);
	return failed;
}

// test 6: queued states arrive in order with none missing
static int test_queued_state(void)
{
	pantilt_state_t state;
	uint16_t expected = 0;
	int failed = 0;
	int i;
	pantilt_t *pt = pantilt_open(NULL);

	if (pt == NULL)
	{
		perror("FAIL: open for queued state");
		return 1;
	}

	for (i = 0; i < 100; i++)
	{
		if (pantilt_get_queued_state(pt, &state, 1000) < 0)
		{
			perror("FAIL: get queued state");
			failed = 1;
			break;
		}

		if (i > 0 && state.sequence != expected)
		{
			printf("FAIL: got sequence %u, expected %u\n", state.sequence, expected);
			failed = 1;
			break;
		}

		expected = state.sequence + 1;
	}

	if (failed == 0)
	{
		printf("PASS: 100 queued states in order\n");
	}

	pantilt_close(pt);
	return failed;
}

// test 7: speeds outside 1 to 150 give EINVAL
static int test_speed_limits(void)
{
	int failed = 0;
	pantilt_t *pt = pantilt_open(NULL);

	if (pt == NULL)
	{
		perror("FAIL: open for speed limits");
		return 1;
	}

	if (pantilt_set_speed(pt, 0, DEFAULT_SPEED) != -1 || errno != EINVAL)
	{
		printf("FAIL: pan speed 0 did not give EINVAL\n");
		failed = 1;
	}

	if (pantilt_set_speed(pt, DEFAULT_SPEED, 151) != -1 || errno != EINVAL)
	{
		printf("FAIL: tilt speed 151 did not give EINVAL\n");
		failed = 1;
	}

	if (failed == 0)
	{
		printf("PASS: bad speeds give EINVAL\n");
	}

	pantilt_close(pt);
	return failed;
}

// Watch 2 seconds of updates and return the biggest pan change between two
static int32_t biggest_pan_step(pantilt_t *pt)
{
	pantilt_state_t state;
	int32_t last_pan = 0;
	int32_t biggest = 0;
	int32_t step;
	int i;

	for (i = 0; i < 100; i++)
	{
		if (pantilt_get_queued_state(pt, &state, 1000) < 0)
		{
			perror("FAIL: get queued state");
			return -1;
		}

		step = abs(state.pan_cdeg - last_pan);
		if (i > 0 && step > biggest)
		{
			biggest = step;
		}

		last_pan = state.pan_cdeg;
	}

	return biggest;
}

// test 8: the mount moves at the speed we set
static int test_set_speed(void)
{
	int32_t speed = 20;
	int32_t step;
	int failed = 0;
	pantilt_t *pt = pantilt_open(NULL);

	if (pt == NULL)
	{
		perror("FAIL: open for set speed");
		return 1;
	}

	if (pantilt_enable(pt) < 0)
	{
		perror("FAIL: enable before set speed");
		failed = 1;
	}

	if (pantilt_set_speed(pt, speed, speed) < 0)
	{
		perror("FAIL: set speed");
		failed = 1;
	}

	if (pantilt_set_position(pt, 10000, 16000) < 0)
	{
		perror("FAIL: set position");
		failed = 1;
	}

	step = biggest_pan_step(pt);
	if (step != speed)
	{
		printf("FAIL: pan moved %d per update, expected %d\n", step, speed);
		failed = 1;
	}

	// put everything back, even if something failed
	if (pantilt_set_speed(pt, DEFAULT_SPEED, DEFAULT_SPEED) < 0)
	{
		perror("FAIL: restore default speed");
		failed = 1;
	}

	if (pantilt_home(pt) < 0)
	{
		perror("FAIL: home after set speed");
		failed = 1;
	}

	sleep(2);

	if (pantilt_disable(pt) < 0)
	{
		perror("FAIL: disable after set speed");
		failed = 1;
	}

	if (failed == 0)
	{
		printf("PASS: set speed\n");
	}

	pantilt_close(pt);
	return failed;
}

// test 9: a NULL handle gives EINVAL instead of crashing
static int test_null_handle(void)
{
	pantilt_state_t state;
	int32_t pan;
	int32_t tilt;

	if (pantilt_enable(NULL) != -1 || errno != EINVAL)
	{
		printf("FAIL: enable NULL did not give EINVAL\n");
		return 1;
	}

	if (pantilt_disable(NULL) != -1 || errno != EINVAL)
	{
		printf("FAIL: disable NULL did not give EINVAL\n");
		return 1;
	}

	if (pantilt_home(NULL) != -1 || errno != EINVAL)
	{
		printf("FAIL: home NULL did not give EINVAL\n");
		return 1;
	}

	if (pantilt_set_position(NULL, 9000, 16500) != -1 || errno != EINVAL)
	{
		printf("FAIL: set position NULL did not give EINVAL\n");
		return 1;
	}

	if (pantilt_set_speed(NULL, DEFAULT_SPEED, DEFAULT_SPEED) != -1 || errno != EINVAL)
	{
		printf("FAIL: set speed NULL did not give EINVAL\n");
		return 1;
	}

	if (pantilt_get_latest_position(NULL, &pan, &tilt) != -1 || errno != EINVAL)
	{
		printf("FAIL: get latest position NULL did not give EINVAL\n");
		return 1;
	}

	if (pantilt_get_latest_state(NULL, &state) != -1 || errno != EINVAL)
	{
		printf("FAIL: get latest state NULL did not give EINVAL\n");
		return 1;
	}

	if (pantilt_get_queued_state(NULL, &state, 0) != -1 || errno != EINVAL)
	{
		printf("FAIL: get queued state NULL did not give EINVAL\n");
		return 1;
	}

	printf("PASS: NULL handle gives EINVAL\n");
	return 0;
}

int main(void)
{
	int failed = 0;

	failed += test_open_close();
	failed += test_open_bad_path();
	failed += test_close_null();
	failed += test_enable_disable();
	failed += test_move_home();
	failed += test_queued_state();
	failed += test_speed_limits();
	failed += test_set_speed();
	failed += test_null_handle();

	if (failed > 0)
	{
		printf("%d test(s) failed\n", failed);
		return 1;
	}

	printf("all tests passed\n");
	return 0;
}
