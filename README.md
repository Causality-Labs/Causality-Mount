# Causality-Mount

Causality Mount is the software stack for a servo-based pan/tilt mount, built for NXP's i.MX8MP SoC. I wanted to learn about asymmetric multiprocessing and RPMsg, so I decided to drive the mount through firmware written for the i.MX8MP's real-time core for more precise control. For the SoC's application cores to communicate with the real-time core, I wrote an RPMsg-based kernel module, allowing seamless communication between the two.

<!-- TODO: GIF of the mount running `trace demo` or interactive mode -->

## What this repo contains:

- **Firmware:** FreeRTOS-based program responsible for stepping the mount to different positions. Runs on the real-time core (Cortex-M7).
- **Kernel Module:** RPMsg-based driver that creates the `/dev/pantilt-mount` device and is responsible for passing commands and state between Linux and the firmware.
- **Userspace Library:** C library (libpantilt) that provides programs with simple functions to move the mount and read its state.
- **Command Line Interface:** Terminal program (`pantilt-cli`) built on `libpantilt`, for moving the mount with single commands, preset movements or live keyboard control.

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

## Design decisions

- **Motion runs on the real-time core.** I mainly wanted to learn about multiprocessing, but this also gave me finer control over the movement. A program only has to send a position and a speed. The real-time core then steps the servos every 20 ms, so the mount moves smoothly even when Linux is busy, without using any Linux CPU time for the stepping.

- **A kernel module instead of raw RPMsg messages.** Learning was the main reason here too, but the module also hides the message format used between the cores. This makes the mount simpler to work with, as programs can use ioctl commands without knowing what the messages look like.

## Demo

<!-- TODO: video of the mount running some traces (replace this line with the video link) -->

`pantilt-cli` controls the mount from a terminal on the board:

```bash
./pantilt-cli enable            # power the servos
./pantilt-cli speed 40 40       # pan and tilt speed, in degrees per second
./pantilt-cli move 45 170       # go to pan 45°, tilt 170°, and wait until it arrives
./pantilt-cli trace nod 5       # nod for 5 seconds
./pantilt-cli trace sweep       # sweep the whole area until Ctrl+C
./pantilt-cli interactive       # steer with the arrow keys or WASD
./pantilt-cli status            # show whether it is enabled, and its position
```


## Key concepts and tools

- **Asymmetric multiprocessing (AMP):** different cores on one chip running different operating systems. Here, Linux runs on the Cortex-A53 cores and FreeRTOS on the Cortex-M7.
- **remoteproc:** the Linux framework for controlling another processor. It loads the firmware onto the Cortex-M7 and starts and stops it.
- **RPMsg:** a messaging protocol for cores that share memory. The firmware announces a named channel, and the kernel module connects to it to exchange commands and state.
- **Linux character device:** a device that programs open like a file. The kernel module provides `/dev/pantilt-mount`, with ioctl for commands and read and poll for state updates.
- **FreeRTOS:** a small real-time operating system for microcontrollers. The firmware uses separate tasks for messages, motion and telemetry, which pass data through queues.

## Building and running

You need the board running Linux 6.4 or newer, with UART4 disabled in the device tree. Keep clear of the mount: it moves to its home position when the firmware starts.

1. Build the firmware by following [firmware/README.md](firmware/README.md).

2. Build the library, command line tool and kernel module on your PC:

   ```bash
   sudo apt install gcc-aarch64-linux-gnu
   make
   make driver KERNEL_SRC=/path/to/kernel/build ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
   ```

3. Copy everything to the board:

   ```bash
   scp firmware/build/pantilt_firmware_cm7.elf root@<board-ip>:/lib/firmware/
   scp kernel/pantilt-mount.ko userland/cli/pantilt-cli root@<board-ip>:
   ```

4. On the board, start the firmware and load the kernel module:

   ```bash
   echo -n pantilt_firmware_cm7.elf > /sys/class/remoteproc/remoteproc0/firmware
   echo start > /sys/class/remoteproc/remoteproc0/state
   insmod pantilt-mount.ko
   ls /dev/pantilt-mount
   ```

The mount is now ready for the commands in [Demo](#demo).

## Licence

This project is under the [MIT License](LICENSE), except for files that carry their own licence notice:

- `kernel/pantilt-mount.c` is GPL-2.0-only.
- `firmware/main.c` and the NXP board, startup and linker files in `firmware/` are BSD-3-Clause.
- The FreeRTOS config headers in `firmware/` are MIT, copyright Amazon.
