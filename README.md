<!-- SPDX-License-Identifier: Apache-2.0 -->
<!-- SPDX-FileCopyrightText: Copyright The Kabot Project Contributors -->

# kabot-zephyr

This repository contains firmware of the Kabot project robot. There are two builds available in the [releases](https://github.com/kabot-io/kabot-zephyr/releases):

- ESP32-S3 OTA update image: `kabot-<version>-esp32s3-zephyr.signed.bin` which is used to update robot firmware using [MCUboot](https://docs.mcuboot.com) (possible to upload using [SMP protocol](https://docs.zephyrproject.org/latest/services/device_mgmt/smp_protocol.html) over WiFi)

- Linux x86-64 native-sim build: `kabot-<version>-native-sim-zephyr.exe` which is a firmware build as a single Linux executable, used for software-in-the-loop (SITL) testing, and emulating the robot.

Generally, it is advisable to update the firmware and test the robot using Graphical User Interface available at [kabot-hmi](https://github.com/kabot-io/kabot-hmi) repository. The hardware files (KiCad and FreeCAD source files) are available at the [kabot-hardware](https://github.com/kabot-io/kabot-hardware) repository.

## Architecture

Firmware architecture is designed to mimic ROS2 pub-sub system. Sensor reading ([State protobuf message](https://github.com/kabot-io/kabot-zephyr/blob/main/app/protos/state_control_msg.proto#L39)) and actuator controls ([Control protobuf message](https://github.com/kabot-io/kabot-zephyr/blob/main/app/protos/state_control_msg.proto#L64)) are passed around using [Zephyr bus (zbus) messaging subsystem](https://docs.zephyrproject.org/latest/services/zbus/index.html).


![Kabot firmware architecture diagram](docs/img/kabot-architecture.drawio.png)

Note: the architecture diagram contains draw.io sources, so it is possible to import it into the editor, or possibly parse it.
## Development

### AI Disclaimer

To be fair, a lot of the code is developed using AI, however the architecture is strictly followed, and the firmware is composed of reusable building blocks. The code is kept human-readable (and -developable). To get a grip about the firmware, it might be a good idea to point your agent of choice into `/docs` directory (where a lot of markdown files are left as a context/knowledge artifacts for the future agents) and ask around.

### Environment

This repository is configured to use a `.devcontainer` for development - to spin up the environment, just open this repository using Visual Studio Code with the [Dev Containers extension](https://marketplace.visualstudio.com/items?itemName=ms-vscode-remote.remote-containers).

For a fresh clone outside the development container, initialize the workspace
(requires Python 3 with `venv` and pip):

```zsh
./scripts/build.zsh --init
```

This creates or reuses `.venv`, installs West, runs `west update`, installs
the Python requirements for Zephyr and its modules, and fetches the Espressif
HAL blobs. `west update` checks out manifest revisions in project repositories,
so review local project changes before rerunning initialization. System build
tools and the Zephyr SDK must still be installed separately.

Python virtual environments are not portable: if an existing `.venv` was
created at a different path, move it aside or remove it before running
`--init` again.

Once the development container is ready, use the project build script:

```zsh
./scripts/build.zsh
```

Default behavior builds the ESP32-S3 firmware with [sysbuild](https://docs.zephyrproject.org/latest/build/sysbuild/index.html) (application + MCUboot),
flashes it, and opens monitor output.

Sysbuild means a single multi-image Zephyr build that
produces both the MCUboot bootloader image and the application image.

Useful options:

```zsh
./scripts/build.zsh --no-flash
./scripts/build.zsh --no-monitor
./scripts/build.zsh --no-build
./scripts/build.zsh --pristine
./scripts/build.zsh --ram-report --no-flash
./scripts/build.zsh --ram-report --no-build --no-flash
./scripts/build.zsh --ram-plot --no-flash
./scripts/build.zsh --ram-report --ram-plot --no-build --no-flash
./scripts/build.zsh --nuke --no-monitor
./scripts/build.zsh --sim
```

`--nuke` is intended for ESP32-S3 initial flashing and it builds the sysbuild pristine image, wipes all flash and writes bootloader and firmware image.

`--ram-report` runs the `west build -t ram_report` target for the application
image (the `app` domain in ESP32-S3 sysbuild, or the native simulator).
It does not disable flashing; use `--no-flash` for report-only operation.
On ESP32-S3, combine it with `--no-build` to report the existing image without
the normal build step. Report failures stop the script before flashing.

`--ram-plot` similarly runs `west build -t ram_plot` to generate a RAM usage
chart. It can be combined with `--ram-report`; both use the same application
image and stop the script on failure.

### USB Ethernet

The ESP32-S3 board configuration enables USB CDC ECM with the robot at
`192.168.77.1/24`. The USB device is enabled at startup and can be connected
to a host afterward. Assign the host USB Ethernet interface `192.168.77.2/24`
and ping `192.168.77.1` to test the link; use a subnet that does not overlap
the Wi-Fi network. The USB interface does not provide DHCP.

USB ECM startup failure is logged and does not prevent other robot services
from starting. State telemetry currently requires Wi-Fi readiness even when
USB Ethernet is connected. The USB VID/PID and advertised power must match
the device's assigned identifiers and actual power design.

Robot services and saved Wi-Fi autoconnect start from `main()`, after Zephyr
has started static threads. Do not move Wi-Fi connection requests into
`SYS_INIT(APPLICATION)`: the ESP32 driver waits for its Wi-Fi event thread,
which cannot run until that initialization phase completes.

### ESP32-S3 external RAM

The board configuration targets 8 MiB of octal PSRAM at 40 MHz, with a
boot-time memory test and a 1 MiB external shared heap. Eligible Wi-Fi/WPA
allocations use that heap; hardware Wi-Fi buffers requiring internal memory
remain internal. `CONFIG_ESP32_WIFI_NET_ALLOC_SPIRAM` relocates the
supported Wi-Fi/network `.noinit` sections, including stacks and packet
pools, to PSRAM. `CONFIG_KABOT_TELEMETRY_STACKS_PSRAM` also moves the state
UDP sender, periodic state publisher, effort state publisher and sensor
subscriber stacks to PSRAM without changing their sizes or priorities.
Disable this option to restore their internal placement. Motor control,
encoder/sensor acquisition, main and kernel stacks remain internal, as
does the kernel heap. Instruction/rodata copying to PSRAM is disabled.

Confirm the module has octal PSRAM before flashing. After enabling it,
validate cold-boot Wi-Fi autoconnect, discovery/claim, USB ECM, settings
writes and MCUboot OTA under concurrent network traffic. PSRAM is
cache-backed, so a successful build is not a substitute for these hardware
checks. Increase the external heap or relocate additional data only after
this configuration is stable.

### Conventions

All of the code must be committed using [conventional commits](https://www.conventionalcommits.org/en/v1.0.0/). They are later used to construct changelog during tagged release.

Build scripts generate [`VERSION`](https://docs.zephyrproject.org/latest/build/version/index.html) file from the latest SemVer tag. `VERSION_TWEAK` is the commit distance from that tag and `EXTRAVERSION` is the sanitized branch name (omitted on the default branch).

### Continuous Integration

CI uploads signed image as a workflow artifact. Pushing a SemVer tag creates a GitHub release with changelog, and both signed image and native-sim build as release assets.

Zephyr automatically uses `APP_VERSION_TWEAK_STRING` for MCUboot signing
version.
