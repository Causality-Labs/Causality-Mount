# Causality-Mount

A pan-tilt camera mount for the NXP i.MX8M Plus, built from the servo signals up: real-time firmware on the Cortex-M7, a Linux kernel driver, a C library and a command line tool.

<!-- TODO: GIF of the mount running `trace demo` or interactive mode -->

## What it does

- **Moves smoothly.** The Cortex-M7 steps both servos every 20 ms at a set speed, whatever Linux is doing.
- **Looks like a normal Linux device.** Programs control it through `/dev/pantilt-mount` instead of building messages for the M7.
- **Reports back 50 times a second.** Programs can read the latest state or a queue of updates.
- **Has a small C library.** `libpantilt` can send a move, or send it and wait for the mount to arrive.
- **Can be driven by hand.** `pantilt-cli` has single moves, repeating movements and live keyboard control.

## How it works

```mermaid
flowchart LR
    subgraph linux["Linux (Cortex-A53)"]
        cli["pantilt-cli"] --> lib["libpantilt"]
        lib -->|"ioctl, read, poll"| drv["pantilt-mount driver"]
    end
    subgraph m7["FreeRTOS (Cortex-M7)"]
        fw["Mount firmware"] -->|"PWM"| servos["Pan and tilt servos"]
    end
    drv -->|"commands over RPMsg"| fw
    fw -->|"state, 50 times a second"| drv
```

| Layer | Job |
|---|---|
| `pantilt-cli` | Turns typed commands and key presses into library calls |
| `libpantilt` | Gives C and C++ programs functions such as `pantilt_move_and_wait()` |
| Driver | Creates `/dev/pantilt-mount`, sends commands to the M7 and keeps its latest state |
| Firmware | Checks the limits, steps towards the target and generates the servo signals |

## Design decisions

- **Motion runs on the M7, not Linux.** Linux can delay a program at any moment, which would show up as jerky movement. Linux only sends the target, and the M7 does the timing.
- **A new target replaces the old one.** Moves are not queued, so the mount always heads for the latest position. This is what makes keyboard control responsive.
- **The mount starts disabled.** After starting up at its home position, the firmware cuts the servo signals and ignores moves until it is told to enable.
- **Waiting is separate from moving.** `pantilt_set_position()` returns straight away for programs that stream positions, and `pantilt_wait_position()` is there for those that need to know when it arrives.
- **Limits are enforced in the firmware.** The command line tool checks angles to give a clear error, but the M7 keeps every move in range whoever sends it.

## Hardware

- FRDM-IMX8MP board (NXP i.MX8M Plus)
- Two hobby servos, driven at 50 Hz with 500 to 2400 µs pulses

| Axis | Range | Home | PWM output | Pad |
|---|---|---|---|---|
| Pan | 0° to 180° | 90° | PWM4 | `SAI5_RXFS` |
| Tilt | 150° to 180° | 165° | PWM1 | `GPIO1_IO01` |

<!-- TODO: servo model, mount, power supply, header pin numbers and a wiring photo -->

## Quick start

You need the board running Linux 6.4 or newer, with UART4 disabled in the device tree. Keep clear of the mount: it moves to its home position when the firmware starts.

1. Build the firmware by following [firmware/README.md](firmware/README.md), then build the rest on your PC:

   ```bash
   sudo apt install gcc-aarch64-linux-gnu
   make
   make driver KERNEL_SRC=/path/to/kernel/build ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
   ```

2. Copy everything to the board:

   ```bash
   scp firmware/build/pantilt_firmware_cm7.elf root@<board-ip>:/lib/firmware/
   scp kernel/pantilt-mount.ko userland/cli/pantilt-cli root@<board-ip>:
   ```

3. On the board, start the firmware and load the driver:

   ```bash
   echo -n pantilt_firmware_cm7.elf > /sys/class/remoteproc/remoteproc0/firmware
   echo start > /sys/class/remoteproc/remoteproc0/state
   insmod pantilt-mount.ko
   ls /dev/pantilt-mount
   ```

4. Move it:

   ```bash
   ./pantilt-cli enable
   ./pantilt-cli speed 40 40
   ./pantilt-cli trace nod 5
   ./pantilt-cli interactive
   ```

`./pantilt-cli --help` lists every command.

## Repository layout

| Folder | Contents | Build or run |
|---|---|---|
| `firmware/` | Cortex-M7 firmware (MCUXpresso SDK, FreeRTOS) | west in Docker, see [firmware/README.md](firmware/README.md) |
| `kernel/` | `pantilt-mount` Linux driver | `make driver` |
| `userland/lib/` | `libpantilt`, the C library applications use | `make lib` |
| `userland/cli/` | `pantilt-cli`, command line tool to control the mount | `make cli` |
| `include/` | Headers shared between components | - |
| `tools/` | Python tests that talk to the firmware over RPMsg | `python3 tools/run_tests.py` on the target |
| `docker/` | Firmware build environment | `./docker/dev.sh` |

Without `KERNEL_SRC`, `make driver` builds for the machine you are on.

Two headers in `include/` are shared between components:

- `pantilt_message.h`: RPMsg messages between the M7 and Linux. `tools/pt_protocol.py` mirrors it, so change both together.
- `pantilt-mount-ioctl.h`: ioctls between the driver and userspace. Applications should use `libpantilt` instead of including this.

## Limitations

- **No position feedback.** The reported angle is where the firmware has told the servos to go, not a measurement. It cannot detect a stalled servo.
- **It can jump when enabled.** If the mount is pushed or sags while disabled, enabling it returns it to its last commanded angle at full servo speed.
- **One mount per board.** The driver creates a single device.

## Licence

This project is under the [MIT License](LICENSE), except for files that carry their own licence notice:

- `kernel/pantilt-mount.c` is GPL-2.0-only.
- `firmware/main.c` and the NXP board, startup and linker files in `firmware/` are BSD-3-Clause.
- The FreeRTOS config headers in `firmware/` are MIT, copyright Amazon.
