# Causality-Mount

Pan-tilt mount for the i.MX8M Plus (FRDM-IMX8MP): Cortex-M7 firmware, Linux kernel driver, userspace library and command line tool.

| Folder | Contents | Build |
|---|---|---|
| `firmware/` | Cortex-M7 firmware (MCUXpresso SDK, FreeRTOS) | west in Docker, see [firmware/README.md](firmware/README.md) |
| `kernel/` | `pantilt-mount` Linux driver | `make driver` |
| `userland/lib/` | `libpantilt`, the C library applications use | `make lib` |
| `userland/cli/` | `pantilt-cli`, command line tool to control the mount | `make cli` |
| `include/` | Headers shared between components | - |
| `tools/` | Python tests that talk to the firmware over RPMsg | `python3 tools/run_tests.py` on the target |
| `docker/` | Firmware build environment | `./docker/dev.sh` |

## Shared headers

- `include/pantilt_message.h`: RPMsg messages between the M7 and Linux. `tools/pt_protocol.py` mirrors it, so change both together.
- `include/pantilt-mount-ioctl.h`: ioctls between the driver and userspace. Applications should use `libpantilt` instead of including this.

The driver sends commands to the M7 over RPMsg and passes its telemetry back to userspace.

## Building the driver and userland

Install the cross compiler with `sudo apt install gcc-aarch64-linux-gnu`, then:

```bash
make          # library and command line tool, for aarch64

# Driver, against the target's kernel build tree
make driver KERNEL_SRC=/path/to/kernel/build ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
```

Without `KERNEL_SRC`, the driver is built for the machine you are on.
`make cli` only builds `pantilt-cli`; copy it to the target and run it there with the driver loaded.

## Licence

This project is under the [MIT License](LICENSE), except for files that carry their own licence notice:

- `kernel/pantilt-mount.c` is GPL-2.0-only.
- `firmware/main.c` and the NXP board, startup and linker files in `firmware/` are BSD-3-Clause.
- The FreeRTOS config headers in `firmware/` are MIT, copyright Amazon.
