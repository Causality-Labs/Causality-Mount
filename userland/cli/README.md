# pantilt-cli

Command line tool for controlling the pan-tilt mount, built on [libpantilt](../lib/README.md). The firmware must be running and the [kernel module](../../kernel/README.md) loaded.

## Building

From the repo root:

```bash
sudo apt install gcc-aarch64-linux-gnu
make cli
scp userland/cli/pantilt-cli root@<board-ip>:
```

It is linked statically, so it has no libraries to install on the board.

## Commands

| Command | What it does |
|---|---|
| `status` | Show whether the mount is enabled, and its pan and tilt |
| `enable` | Power the servos |
| `disable` | Cut power to the servos |
| `speed <pan> <tilt>` | Set the speed, from 1 to 75 degrees per second |
| `home` | Go to the home position (pan 90°, tilt 165°) |
| `move <pan> <tilt>` | Go to an angle in degrees: pan 0 to 180, tilt 150 to 180 |
| `trace <name> [seconds]` | Repeat a preset movement |
| `interactive` | Move with the keyboard |

Run `./pantilt-cli --help` to see this on the board.

```bash
./pantilt-cli enable
./pantilt-cli speed 40 40
./pantilt-cli move 45 170
./pantilt-cli status
```

- Enable the mount before using `home`, `move`, `trace` or `interactive`.
- `move` waits until the mount arrives. `home` returns straight away.
- The speed applies to every command, and lasts until the firmware restarts.

## Traces

| Name | Movement |
|---|---|
| `nod` | Tilt up and down |
| `shake` | Pan left and right |
| `sweep` | Pan from side to side across the full range |
| `scan` | Sweep at several tilt heights |
| `demo` | Tour the limits, then go home |

```bash
./pantilt-cli trace nod 5     # for 5 seconds
./pantilt-cli trace scan      # until Ctrl+C
```

A trace always finishes its current pass, so it can run a little longer than the time given. Press Ctrl+C twice to quit immediately.

## Interactive mode

| Key | Action |
|---|---|
| Arrow keys or WASD | Pan and tilt |
| `+` / `-` | Change the step size, from 0.5° to 5° per key press |
| `h` | Go home |
| `q` or Ctrl+C | Quit |

The current position and step size are shown as the mount moves.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Success |
| 1 | The mount or device failed, or the mount is disabled |
| 2 | The command was typed wrong |
