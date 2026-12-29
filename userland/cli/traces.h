#ifndef TRACES_H
#define TRACES_H

#include <stddef.h>

#include "pantilt.h"

#define MOVE_TIMEOUT_MS (200 * 1000)

typedef struct
{
	const char *name;
	const char *help;
	int (*run)(pantilt_t *pt);
} trace_t;

extern const trace_t traces[];
extern const size_t num_traces;

#endif
