# pantilt-mount kernel module

Linux driver that connects programs to the mount's firmware on the Cortex-M7. It binds to the `pantilt-mount` RPMsg channel and creates the `/dev/pantilt-mount` device.

Paths below are relative to the repo root.

## Building

The module has to be built against the kernel running on the board, version 6.4 or newer:

```bash
sudo apt install gcc-aarch64-linux-gnu
make driver KERNEL_SRC=/path/to/kernel/build ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
```

This creates `kernel/pantilt-mount.ko`. The Makefile also has the `modules` and `modules_install` targets that Yocto's `module.bbclass` uses.

## Loading

Start the firmware first, see [firmware/README.md](../firmware/README.md). Then, on the board:

```bash
insmod pantilt-mount.ko
dmesg | grep "channel up"
ls /dev/pantilt-mount
```

Before stopping the firmware or unloading the module, close any program that is using the mount:

```bash
rmmod pantilt-mount
```

## Interface

Programs should normally use `libpantilt` (`userland/lib/`) instead of calling the driver directly.

| ioctl | What it does |
|---|---|
| `PANTILT_ENABLE` | Power the servos |
| `PANTILT_DISABLE` | Cut power to the servos |
| `PANTILT_HOME` | Go to the home position |
| `PANTILT_SET_POS` | Go to a pan and tilt angle |
| `PANTILT_SET_SPEED` | Set how far each axis moves per 20 ms step |
| `PANTILT_GET_STATE` | Get the latest state |

- `read()` returns the oldest queued state update, one `pt_tel_t` at a time. It waits for one unless the device was opened with `O_NONBLOCK`.
- `poll()` reports when an update is ready to read.

The ioctls and their structs are in [pantilt-mount-ioctl.h](../include/pantilt-mount-ioctl.h), and `pt_tel_t` is in [pantilt_message.h](../include/pantilt_message.h). Angles are in centidegrees, so 9000 is 90°.

A successful command means the message was sent to the firmware, not that the mount has moved.
