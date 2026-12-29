#include <stddef.h>
#include <stdint.h>

#include "traces.h"

// Must match the mount config in firmware/main.c
#define PAN_MIN_CDEG 0
#define PAN_MAX_CDEG 18000
#define PAN_HOME_CDEG 9000
#define TILT_MIN_CDEG 15000
#define TILT_MAX_CDEG 18000
#define TILT_HOME_CDEG 16500

#define NOD_TILT_LOW_CDEG 15500
#define NOD_TILT_HIGH_CDEG 17500
#define SHAKE_PAN_LOW_CDEG 6000
#define SHAKE_PAN_HIGH_CDEG 12000
#define SCAN_TILT_STEP_CDEG 1500

static int trace_nod(pantilt_t *pt)
{
	if (pantilt_move_and_wait(pt, PAN_HOME_CDEG, NOD_TILT_LOW_CDEG,
				  MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	if (pantilt_move_and_wait(pt, PAN_HOME_CDEG, NOD_TILT_HIGH_CDEG,
				  MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	return pantilt_move_and_wait(pt, PAN_HOME_CDEG, TILT_HOME_CDEG, MOVE_TIMEOUT_MS);
}

static int trace_shake(pantilt_t *pt)
{
	if (pantilt_move_and_wait(pt, SHAKE_PAN_LOW_CDEG, TILT_HOME_CDEG,
				  MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	if (pantilt_move_and_wait(pt, SHAKE_PAN_HIGH_CDEG, TILT_HOME_CDEG,
				  MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	return pantilt_move_and_wait(pt, PAN_HOME_CDEG, TILT_HOME_CDEG, MOVE_TIMEOUT_MS);
}

static int trace_sweep(pantilt_t *pt)
{
	if (pantilt_move_and_wait(pt, PAN_MIN_CDEG, TILT_HOME_CDEG, MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	return pantilt_move_and_wait(pt, PAN_MAX_CDEG, TILT_HOME_CDEG, MOVE_TIMEOUT_MS);
}

static int trace_scan(pantilt_t *pt)
{
	int32_t tilt;

	for (tilt = TILT_MIN_CDEG; tilt <= TILT_MAX_CDEG; tilt += SCAN_TILT_STEP_CDEG)
	{
		if (pantilt_move_and_wait(pt, PAN_MIN_CDEG, tilt, MOVE_TIMEOUT_MS) < 0)
		{
			return -1;
		}

		if (pantilt_move_and_wait(pt, PAN_MAX_CDEG, tilt, MOVE_TIMEOUT_MS) < 0)
		{
			return -1;
		}
	}

	return 0;
}

static int trace_demo(pantilt_t *pt)
{
	if (pantilt_move_and_wait(pt, PAN_MIN_CDEG, TILT_MIN_CDEG, MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	if (pantilt_move_and_wait(pt, PAN_MAX_CDEG, TILT_MIN_CDEG, MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	if (pantilt_move_and_wait(pt, PAN_MAX_CDEG, TILT_MAX_CDEG, MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	if (pantilt_move_and_wait(pt, PAN_MIN_CDEG, TILT_MAX_CDEG, MOVE_TIMEOUT_MS) < 0)
	{
		return -1;
	}

	return pantilt_move_and_wait(pt, PAN_HOME_CDEG, TILT_HOME_CDEG, MOVE_TIMEOUT_MS);
}

const trace_t traces[] = {
	{"nod", "tilt up and down", trace_nod},
	{"shake", "pan left and right", trace_shake},
	{"sweep", "pan from side to side", trace_sweep},
	{"scan", "sweep at several tilt heights", trace_scan},
	{"demo", "tour the limits, then go home", trace_demo},
};

const size_t num_traces = sizeof(traces) / sizeof(traces[0]);
