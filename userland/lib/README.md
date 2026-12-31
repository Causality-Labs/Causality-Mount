# libpantilt

C library for controlling the pan-tilt mount from Linux programs. It talks to the mount through the `/dev/pantilt-mount` device, so the [kernel module](../../kernel/README.md) must be loaded first.

Commands below are run from the repo root.

## Building

```bash
sudo apt install gcc-aarch64-linux-gnu
make lib
```

This creates the static library `userland/lib/libpantilt.a`. To use a different toolchain, set `CROSS_COMPILE`.

## Example

This powers the servos, moves to pan 45°, tilt 170°, and waits until the mount gets there:

```c
#include <stdio.h>

#include "pantilt.h"

int main(void)
{
	pantilt_t *pt = pantilt_open(NULL);

	if (pt == NULL)
	{
		perror("pantilt_open");
		return 1;
	}

	if (pantilt_enable(pt) < 0)
	{
		perror("pantilt_enable");
		pantilt_close(pt);
		return 1;
	}

	if (pantilt_move_and_wait(pt, 4500, 17000, 10000) < 0)
	{
		perror("pantilt_move_and_wait");
		pantilt_close(pt);
		return 1;
	}

	pantilt_close(pt);
	return 0;
}
```

To build it as `example.c`:

```bash
aarch64-linux-gnu-gcc -static -Iuserland/lib -o example example.c userland/lib/libpantilt.a
```

## Functions

| Function | What it does |
|---|---|
| `pantilt_open` | Open the mount |
| `pantilt_close` | Close the mount, leaving the servos as they are |
| `pantilt_enable` | Power the servos |
| `pantilt_disable` | Cut power to the servos |
| `pantilt_home` | Start moving to the home position |
| `pantilt_set_position` | Start moving to a position |
| `pantilt_set_speed` | Set the speed of each axis |
| `pantilt_wait_position` | Wait until the mount reaches a position |
| `pantilt_move_and_wait` | Move to a position and wait until the mount reaches it |
| `pantilt_get_latest_position` | Get the current position |
| `pantilt_get_latest_state` | Get the current position, timestamp and enabled status |
| `pantilt_get_queued_state` | Get every state update in order, 50 per second |

Functions that return an `int` give 0 on success, or -1 with `errno` set. The full description of each function is in [pantilt.h](pantilt.h).

## Units and limits

| | Unit | Range | Default |
|---|---|---|---|
| Pan | centidegrees | 0 to 18000 (0° to 180°) | 9000 (home) |
| Tilt | centidegrees | 15000 to 18000 (150° to 180°) | 16500 (home) |
| Speed | centidegrees per 20 ms | 1 to 150 (0.5 to 75°/s) | 75 (37.5°/s) |

## Good to know

- **Enable the mount first.** Moves sent while it is disabled are ignored, but still return 0.
- **Keep angles within the limits.** The mount stops at the nearest limit, so waiting for an angle outside them never succeeds.
- **Positions are commanded, not measured.** The servos give no feedback, so the real position can lag slightly.
- **Only one program should read queued states.** The queue is shared, and opening the device empties it.
