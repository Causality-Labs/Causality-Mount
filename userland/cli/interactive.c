#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

#include "interactive.h"
#include "mount_limits.h"

// How long to wait for a key before refreshing the position
#define KEY_WAIT_MS 100
// How long to wait for the rest of an arrow key after ESC
#define ESC_WAIT_MS 50

#define STEP_DEFAULT_CDEG 100
#define STEP_CHANGE_CDEG 50
#define STEP_MIN_CDEG 50
#define STEP_MAX_CDEG 500
// Furthest the target can get ahead of the mount, so it stops soon after a key
// is released
#define MAX_LEAD_CDEG 500

enum
{
	KEY_ERROR = -1,
	KEY_NONE = 0,
	KEY_UP = 256, // above any single byte, so it cannot match a normal key
	KEY_DOWN,
	KEY_RIGHT,
	KEY_LEFT,
};

// Where the keys are steering the mount, in centidegrees
typedef struct
{
	int32_t pan;
	int32_t tilt;
	int32_t step;
} jog_t;

static struct termios saved_settings;
static volatile sig_atomic_t stop_requested;

// Send keys straight away, without waiting for Enter or printing them
static int enable_raw_mode(void)
{
	struct termios raw;

	if (tcgetattr(STDIN_FILENO, &saved_settings) < 0)
	{
		return -1;
	}

	raw = saved_settings;
	raw.c_lflag &= ~(ICANON | ECHO);

	return tcsetattr(STDIN_FILENO, TCSANOW, &raw);
}

static void restore_terminal(void)
{
	tcsetattr(STDIN_FILENO, TCSANOW, &saved_settings);
}

// Returns KEY_NONE if nothing arrives in time or a signal interrupts
static int read_byte(int timeout_ms)
{
	struct pollfd pfd = {.fd = STDIN_FILENO, .events = POLLIN};
	unsigned char byte;
	int ready = poll(&pfd, 1, timeout_ms);

	if (ready == 0 || (ready < 0 && errno == EINTR))
	{
		return KEY_NONE;
	}

	if (ready < 0 || read(STDIN_FILENO, &byte, 1) != 1)
	{
		return KEY_ERROR;
	}

	return byte;
}

// Arrow keys arrive as three bytes: ESC [ and a letter from A to D
static int read_key(void)
{
	int key = read_byte(KEY_WAIT_MS);

	if (key != '\x1b')
	{
		return key;
	}

	if (read_byte(ESC_WAIT_MS) != '[')
	{
		return KEY_NONE;
	}

	switch (read_byte(ESC_WAIT_MS))
	{
		case 'A':
		{
			return KEY_UP;
		}
		case 'B':
		{
			return KEY_DOWN;
		}
		case 'C':
		{
			return KEY_RIGHT;
		}
		case 'D':
		{
			return KEY_LEFT;
		}
		default:
		{
			return KEY_NONE;
		}
	}
}

static int32_t clamp(int32_t value, int32_t min, int32_t max)
{
	if (value < min)
	{
		return min;
	}

	if (value > max)
	{
		return max;
	}

	return value;
}

static int32_t nudge(int32_t target, int32_t change, int32_t current,
		     int32_t min, int32_t max)
{
	target = clamp(target + change, current - MAX_LEAD_CDEG, current + MAX_LEAD_CDEG);
	return clamp(target, min, max);
}

static int handle_key(pantilt_t *pt, jog_t *jog, int key)
{
	pantilt_state_t state;

	if (pantilt_get_latest_state(pt, &state) < 0)
	{
		return -1;
	}

	switch (key)
	{
		case KEY_UP:
		case 'w':
		{
			jog->tilt = nudge(jog->tilt, jog->step, state.tilt_cdeg,
					  TILT_MIN_CDEG, TILT_MAX_CDEG);
			break;
		}
		case KEY_DOWN:
		case 's':
		{
			jog->tilt = nudge(jog->tilt, -jog->step, state.tilt_cdeg,
					  TILT_MIN_CDEG, TILT_MAX_CDEG);
			break;
		}
		case KEY_RIGHT:
		case 'd':
		{
			jog->pan = nudge(jog->pan, jog->step, state.pan_cdeg,
					 PAN_MIN_CDEG, PAN_MAX_CDEG);
			break;
		}
		case KEY_LEFT:
		case 'a':
		{
			jog->pan = nudge(jog->pan, -jog->step, state.pan_cdeg,
					 PAN_MIN_CDEG, PAN_MAX_CDEG);
			break;
		}
		case 'h':
		{
			jog->pan = PAN_HOME_CDEG;
			jog->tilt = TILT_HOME_CDEG;
			break;
		}
		case '+':
		{
			jog->step = clamp(jog->step + STEP_CHANGE_CDEG, STEP_MIN_CDEG,
					  STEP_MAX_CDEG);
			return 0;
		}
		case '-':
		{
			jog->step = clamp(jog->step - STEP_CHANGE_CDEG, STEP_MIN_CDEG,
					  STEP_MAX_CDEG);
			return 0;
		}
		default:
		{
			return 0;
		}
	}

	return pantilt_set_position(pt, jog->pan, jog->tilt);
}

static void handle_stop(int sig)
{
	(void)sig;
	stop_requested = 1;
}

static int show_position(pantilt_t *pt, const jog_t *jog)
{
	pantilt_state_t state;

	if (pantilt_get_latest_state(pt, &state) < 0)
	{
		return -1;
	}

	if (!state.enabled)
	{
		errno = EPERM;
		return -1;
	}

	// \r goes back to the start of the line, so it overwrites itself
	printf("\rpan %6.2f  tilt %6.2f  step %.1f ", state.pan_cdeg / 100.0,
	       state.tilt_cdeg / 100.0, jog->step / 100.0);
	fflush(stdout);
	return 0;
}

int run_interactive(pantilt_t *pt)
{
	struct sigaction action = {0};
	pantilt_state_t state;
	jog_t jog;
	int result = 0;
	int saved_errno;
	int key;

	if (pantilt_get_latest_state(pt, &state) < 0)
	{
		return -1;
	}

	jog.pan = state.pan_cdeg;
	jog.tilt = state.tilt_cdeg;
	jog.step = STEP_DEFAULT_CDEG;

	action.sa_handler = handle_stop;
	sigemptyset(&action.sa_mask);
	sigaction(SIGINT, &action, NULL);
	sigaction(SIGTERM, &action, NULL);

	if (enable_raw_mode() < 0)
	{
		return -1;
	}

	printf("arrows/wasd move, +/- step size, h home, q quit\n");

	while (!stop_requested)
	{
		key = read_key();

		if (key == 'q')
		{
			break;
		}

		if (key == KEY_ERROR || handle_key(pt, &jog, key) < 0 ||
		    show_position(pt, &jog) < 0)
		{
			result = -1;
			break;
		}
	}

	// the caller prints errno, so do not let the cleanup change it
	saved_errno = errno;
	restore_terminal();
	printf("\n");
	errno = saved_errno;
	return result;
}
