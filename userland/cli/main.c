// pantilt-cli: command line tool for the pan-tilt mount, using libpantilt
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "interactive.h"
#include "pantilt.h"
#include "traces.h"

#define EXIT_OK 0
#define EXIT_MOUNT 1 // the mount or device failed
#define EXIT_USAGE 2 // the command was typed wrong

// The mount reports its state every 20 ms, so allow 100 ms for a change to show
#define ENABLED_CHECKS 10
#define ENABLED_CHECK_US (10 * 1000)

// Limits in degrees, must match the mount config in firmware/main.c
#define PAN_MIN 0.0
#define PAN_MAX 180.0
#define TILT_MIN 150.0
#define TILT_MAX 180.0

// Speed limits in degrees per second
#define SPEED_MIN 1.0
#define SPEED_MAX 75.0
// The mount steps every 20 ms, so 1 centidegree per step is 50 per second
#define SPEED_CDEG_PER_STEP 50

#define TRACE_SECONDS_MIN 1.0
#define TRACE_SECONDS_MAX 86400.0
#define TRACE_FOREVER -1

static volatile sig_atomic_t stop_requested;

static void handle_sigint(int sig)
{
	(void)sig;
	stop_requested = 1;
}

static int64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void print_usage(FILE *out)
{
	size_t i;

	fprintf(out, "Usage: pantilt-cli <command>\n");
	fprintf(out, "\n");
	fprintf(out, "Commands:\n");
	fprintf(out, "  status             show enabled, pan and tilt\n");
	fprintf(out, "  enable             power the servos\n");
	fprintf(out, "  disable            cut power to the servos\n");
	fprintf(out, "  speed <pan> <tilt> set the speed in degrees per second\n");
	fprintf(out, "                     %.0f to %.0f, lasts until the mount restarts\n",
		SPEED_MIN, SPEED_MAX);
	fprintf(out, "  home               go to the home position\n");
	fprintf(out, "  move <pan> <tilt>  go to an angle in degrees\n");
	fprintf(out, "                     pan %.0f to %.0f, tilt %.0f to %.0f\n",
		PAN_MIN, PAN_MAX, TILT_MIN, TILT_MAX);
	fprintf(out, "  interactive        move with the keyboard\n");
	fprintf(out, "  trace <name> [seconds]\n");
	fprintf(out, "                     repeat a preset movement for a time, or until\n");
	fprintf(out, "                     Ctrl+C if no time is given\n");

	for (i = 0; i < num_traces; i++)
	{
		fprintf(out, "                     %-6s %s\n", traces[i].name, traces[i].help);
	}

	fprintf(out, "\n");
	fprintf(out, "Options:\n");
	fprintf(out, "  -h, --help         show this help\n");
}

// Open the mount. Prints an error and returns NULL if it fails
static pantilt_t *open_mount(void)
{
	pantilt_t *pt = pantilt_open(NULL);

	if (pt == NULL)
	{
		fprintf(stderr, "pantilt-cli: cannot open %s: %s\n",
			PANTILT_DEFAULT_DEVICE, strerror(errno));
	}

	return pt;
}

// Read the latest state. Prints an error and returns -1 if it fails
static int read_state(pantilt_t *pt, pantilt_state_t *state)
{
	if (pantilt_get_latest_state(pt, state) == 0)
	{
		return 0;
	}

	if (errno == ENODATA)
	{
		fprintf(stderr, "pantilt-cli: the mount has not reported its state yet\n");
	}
	else
	{
		fprintf(stderr, "pantilt-cli: cannot read the state: %s\n", strerror(errno));
	}

	return -1;
}

// The mount ignores moves while disabled, so check before sending one.
// Checks more than once so "pantilt-cli enable && pantilt-cli home" works.
// Prints an error and returns -1 if the mount is not enabled
static int require_enabled(pantilt_t *pt)
{
	pantilt_state_t state;
	int i;

	for (i = 0; i < ENABLED_CHECKS; i++)
	{
		if (read_state(pt, &state) < 0)
		{
			return -1;
		}

		if (state.enabled)
		{
			return 0;
		}

		usleep(ENABLED_CHECK_US);
	}

	fprintf(stderr, "pantilt-cli: the mount is disabled, run 'pantilt-cli enable' first\n");
	return -1;
}

// Turn text like "100.5" into hundredths (10050). The name is used in errors.
// Prints an error and returns -1 if it is not a number or is out of range
static int parse_hundredths(const char *name, const char *text, double min, double max,
		       int32_t *hundredths)
{
	char *end;
	double value = strtod(text, &end);

	// no number at the start, or extra text after it
	if (end == text || *end != '\0')
	{
		fprintf(stderr, "pantilt-cli: %s '%s' is not a number\n", name, text);
		return -1;
	}

	// written this way round so "nan" is rejected too
	if (!(value >= min && value <= max))
	{
		fprintf(stderr, "pantilt-cli: %s %s is out of range (%.0f to %.0f)\n",
			name, text, min, max);
		return -1;
	}

	// add 0.5 to round to nearest
	*hundredths = (int32_t)(value * 100.0 + 0.5);
	return 0;
}

// Each command returns the program's exit code
static int cmd_status(void)
{
	pantilt_state_t state;
	pantilt_t *pt = open_mount();

	if (pt == NULL)
	{
		return EXIT_MOUNT;
	}

	if (read_state(pt, &state) < 0)
	{
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	pantilt_close(pt);

	if (state.enabled)
	{
		printf("enabled: yes\n");
	}
	else
	{
		printf("enabled: no\n");
	}

	// the library uses centidegrees, people use degrees
	printf("pan:     %.2f\n", state.pan_cdeg / 100.0);
	printf("tilt:    %.2f\n", state.tilt_cdeg / 100.0);
	return EXIT_OK;
}

static int cmd_enable(void)
{
	pantilt_t *pt = open_mount();

	if (pt == NULL)
	{
		return EXIT_MOUNT;
	}

	if (pantilt_enable(pt) < 0)
	{
		fprintf(stderr, "pantilt-cli: cannot enable the mount: %s\n", strerror(errno));
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	pantilt_close(pt);
	return EXIT_OK;
}

static int cmd_disable(void)
{
	pantilt_t *pt = open_mount();

	if (pt == NULL)
	{
		return EXIT_MOUNT;
	}

	if (pantilt_disable(pt) < 0)
	{
		fprintf(stderr, "pantilt-cli: cannot disable the mount: %s\n", strerror(errno));
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	pantilt_close(pt);
	return EXIT_OK;
}

static int cmd_speed(int num_args, char **args)
{
	int32_t pan;
	int32_t tilt;
	pantilt_t *pt;

	if (num_args != 2)
	{
		fprintf(stderr, "pantilt-cli: speed needs <pan> and <tilt>\n");
		return EXIT_USAGE;
	}

	if (parse_hundredths("pan speed", args[0], SPEED_MIN, SPEED_MAX, &pan) < 0)
	{
		return EXIT_USAGE;
	}

	if (parse_hundredths("tilt speed", args[1], SPEED_MIN, SPEED_MAX, &tilt) < 0)
	{
		return EXIT_USAGE;
	}

	// convert to centidegrees per step, rounded to nearest
	pan = (pan + SPEED_CDEG_PER_STEP / 2) / SPEED_CDEG_PER_STEP;
	tilt = (tilt + SPEED_CDEG_PER_STEP / 2) / SPEED_CDEG_PER_STEP;

	pt = open_mount();

	if (pt == NULL)
	{
		return EXIT_MOUNT;
	}

	if (pantilt_set_speed(pt, pan, tilt) < 0)
	{
		fprintf(stderr, "pantilt-cli: cannot set the speed: %s\n", strerror(errno));
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	pantilt_close(pt);
	return EXIT_OK;
}

static int cmd_home(void)
{
	pantilt_t *pt = open_mount();

	if (pt == NULL)
	{
		return EXIT_MOUNT;
	}

	if (require_enabled(pt) < 0)
	{
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	if (pantilt_home(pt) < 0)
	{
		fprintf(stderr, "pantilt-cli: cannot send the mount home: %s\n", strerror(errno));
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	pantilt_close(pt);
	return EXIT_OK;
}

static void print_move_error(void)
{
	if (errno == ETIMEDOUT)
	{
		fprintf(stderr, "pantilt-cli: the mount did not reach the position in time\n");
	}
	else if (errno == EPERM)
	{
		fprintf(stderr, "pantilt-cli: the mount was disabled during the move\n");
	}
	else
	{
		fprintf(stderr, "pantilt-cli: cannot move the mount: %s\n", strerror(errno));
	}
}

static int cmd_move(int num_args, char **args)
{
	int32_t pan;
	int32_t tilt;
	pantilt_t *pt;

	if (num_args != 2)
	{
		fprintf(stderr, "pantilt-cli: move needs <pan> and <tilt>\n");
		return EXIT_USAGE;
	}

	if (parse_hundredths("pan", args[0], PAN_MIN, PAN_MAX, &pan) < 0)
	{
		return EXIT_USAGE;
	}

	if (parse_hundredths("tilt", args[1], TILT_MIN, TILT_MAX, &tilt) < 0)
	{
		return EXIT_USAGE;
	}

	pt = open_mount();

	if (pt == NULL)
	{
		return EXIT_MOUNT;
	}

	if (require_enabled(pt) < 0)
	{
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	if (pantilt_move_and_wait(pt, pan, tilt, MOVE_TIMEOUT_MS) < 0)
	{
		print_move_error();
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	pantilt_close(pt);
	return EXIT_OK;
}

// Repeat a trace until the time is up or Ctrl+C. Always finishes the current pass
static int run_trace(int (*trace)(pantilt_t *pt), int32_t duration_ms)
{
	struct sigaction action = {0};
	int64_t start;
	pantilt_t *pt = open_mount();

	if (pt == NULL)
	{
		return EXIT_MOUNT;
	}

	if (require_enabled(pt) < 0)
	{
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	action.sa_handler = handle_sigint;
	// SA_RESETHAND makes a second Ctrl+C quit immediately
	action.sa_flags = SA_RESTART | SA_RESETHAND;
	sigemptyset(&action.sa_mask);
	sigaction(SIGINT, &action, NULL);

	start = now_ms();

	while (!stop_requested)
	{
		if (trace(pt) < 0)
		{
			print_move_error();
			pantilt_close(pt);
			return EXIT_MOUNT;
		}

		if (duration_ms != TRACE_FOREVER && now_ms() - start >= duration_ms)
		{
			break;
		}
	}

	pantilt_close(pt);
	return EXIT_OK;
}

static int cmd_trace(int num_args, char **args)
{
	int32_t duration_ms = TRACE_FOREVER;
	size_t i;

	if (num_args < 1 || num_args > 2)
	{
		fprintf(stderr, "pantilt-cli: trace needs a <name> and optional [seconds]\n");
		return EXIT_USAGE;
	}

	if (num_args == 2)
	{
		if (parse_hundredths("seconds", args[1], TRACE_SECONDS_MIN, TRACE_SECONDS_MAX,
				&duration_ms) < 0)
		{
			return EXIT_USAGE;
		}

		// hundredths of a second to milliseconds
		duration_ms *= 10;
	}

	for (i = 0; i < num_traces; i++)
	{
		if (strcmp(args[0], traces[i].name) == 0)
		{
			return run_trace(traces[i].run, duration_ms);
		}
	}

	fprintf(stderr, "pantilt-cli: unknown trace '%s'\n", args[0]);
	return EXIT_USAGE;
}

static int cmd_interactive(void)
{
	pantilt_t *pt;

	if (!isatty(STDIN_FILENO))
	{
		fprintf(stderr, "pantilt-cli: interactive needs a terminal\n");
		return EXIT_USAGE;
	}

	pt = open_mount();

	if (pt == NULL)
	{
		return EXIT_MOUNT;
	}

	if (require_enabled(pt) < 0)
	{
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	if (run_interactive(pt) < 0)
	{
		print_move_error();
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	pantilt_close(pt);
	return EXIT_OK;
}

int main(int argc, char *argv[])
{
	const char *command;
	char **args;
	int num_args;

	if (argc < 2)
	{
		print_usage(stderr);
		return EXIT_USAGE;
	}

	// argv is the program name, then the command, then the command's arguments
	command = argv[1];
	args = &argv[2];
	num_args = argc - 2;

	if (strcmp(command, "-h") == 0 || strcmp(command, "--help") == 0)
	{
		print_usage(stdout);
		return EXIT_OK;
	}

	if (strcmp(command, "status") == 0)
	{
		return cmd_status();
	}
	else if (strcmp(command, "enable") == 0)
	{
		return cmd_enable();
	}
	else if (strcmp(command, "disable") == 0)
	{
		return cmd_disable();
	}
	else if (strcmp(command, "speed") == 0)
	{
		return cmd_speed(num_args, args);
	}
	else if (strcmp(command, "home") == 0)
	{
		return cmd_home();
	}
	else if (strcmp(command, "move") == 0)
	{
		return cmd_move(num_args, args);
	}
	else if (strcmp(command, "interactive") == 0)
	{
		return cmd_interactive();
	}
	else if (strcmp(command, "trace") == 0)
	{
		return cmd_trace(num_args, args);
	}

	fprintf(stderr, "pantilt-cli: unknown command '%s'\n", command);
	return EXIT_USAGE;
}
