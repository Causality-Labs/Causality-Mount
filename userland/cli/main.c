// pantilt: command line tool for the pan-tilt mount, using libpantilt
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "pantilt.h"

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

static void print_usage(FILE *out)
{
	fprintf(out, "Usage: pantilt <command>\n");
	fprintf(out, "\n");
	fprintf(out, "Commands:\n");
	fprintf(out, "  status             show enabled, pan and tilt\n");
	fprintf(out, "  enable             power the servos\n");
	fprintf(out, "  disable            cut power to the servos\n");
	fprintf(out, "  home               go to the home position\n");
	fprintf(out, "  move <pan> <tilt>  go to an angle in degrees\n");
	fprintf(out, "                     pan %.0f to %.0f, tilt %.0f to %.0f\n",
		PAN_MIN, PAN_MAX, TILT_MIN, TILT_MAX);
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
		fprintf(stderr, "pantilt: cannot open %s: %s\n",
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
		fprintf(stderr, "pantilt: the mount has not reported its state yet\n");
	}
	else
	{
		fprintf(stderr, "pantilt: cannot read the state: %s\n", strerror(errno));
	}

	return -1;
}

// The mount ignores moves while disabled, so check before sending one.
// Checks more than once so "pantilt enable && pantilt home" works.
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

	fprintf(stderr, "pantilt: the mount is disabled, run 'pantilt enable' first\n");
	return -1;
}

// Turn text like "100.5" into centidegrees. The name is used in error messages.
// Prints an error and returns -1 if it is not a number or is out of range
static int parse_angle(const char *name, const char *text, double min, double max,
		       int32_t *cdeg)
{
	char *end;
	double degrees = strtod(text, &end);

	// end is where strtod stopped: at the start means no number was found,
	// before the end of the text means there was something after the number
	if (end == text || *end != '\0')
	{
		fprintf(stderr, "pantilt: %s '%s' is not a number\n", name, text);
		return -1;
	}

	// written this way round so "nan" is rejected too
	if (!(degrees >= min && degrees <= max))
	{
		fprintf(stderr, "pantilt: %s %s is out of range (%.0f to %.0f)\n",
			name, text, min, max);
		return -1;
	}

	// add 0.5 to round to the nearest centidegree instead of down
	*cdeg = (int32_t)(degrees * 100.0 + 0.5);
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
		fprintf(stderr, "pantilt: cannot enable the mount: %s\n", strerror(errno));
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
		fprintf(stderr, "pantilt: cannot disable the mount: %s\n", strerror(errno));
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
		fprintf(stderr, "pantilt: cannot send the mount home: %s\n", strerror(errno));
		pantilt_close(pt);
		return EXIT_MOUNT;
	}

	pantilt_close(pt);
	return EXIT_OK;
}

// args are the words after "move"
static int cmd_move(int num_args, char *args[])
{
	pantilt_t *pt;
	int32_t pan;
	int32_t tilt;

	if (num_args != 2)
	{
		fprintf(stderr, "Usage: pantilt move <pan> <tilt>\n");
		return EXIT_USAGE;
	}

	if (parse_angle("pan", args[0], PAN_MIN, PAN_MAX, &pan) < 0)
	{
		return EXIT_USAGE;
	}

	if (parse_angle("tilt", args[1], TILT_MIN, TILT_MAX, &tilt) < 0)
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

	if (pantilt_set_position(pt, pan, tilt) < 0)
	{
		fprintf(stderr, "pantilt: cannot move the mount: %s\n", strerror(errno));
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
	else if (strcmp(command, "home") == 0)
	{
		return cmd_home();
	}
	else if (strcmp(command, "move") == 0)
	{
		return cmd_move(num_args, args);
	}

	fprintf(stderr, "pantilt: unknown command '%s'\n", command);
	return EXIT_USAGE;
}
