#!/usr/bin/zsh
# Build script for ESP32-S3 DevKit C
#
# Usage:
#   ./build.zsh                 # Build, flash, and monitor
#   ./build.zsh --init          # Set up west, projects, and Python dependencies
#   ./build.zsh --no-flash      # Build only, skip flashing
#   ./build.zsh --no-monitor    # Build and flash, skip monitoring
#   ./build.zsh --no-build      # Skip building the image and just flash the existing build
#   ./build.zsh --sim           # Build for native_sim instead of ESP32
#   ./build.zsh --pristine      # Pristine build before flashing
#   ./build.zsh --ram-report --no-flash # Build and report RAM usage without flashing
#   ./build.zsh --ram-plot --no-flash # Build and plot RAM usage without flashing
#   ./build.zsh --nuke          # Erase flash, pristine build, and full-chain flash
#
# Options:
#   --init        Set up west, projects, and Python dependencies, then exit
#   --no-flash    Skip flashing the device after build
#   --no-monitor  Skip launching serial monitor after flashing
#   --no-build    Skip building the image and just flash the existing build
#   --sim         Build for native_sim instead of esp32s3
#   --pristine    Run a pristine build
#   --ram-report  Print application RAM usage after building
#   --ram-plot    Generate application RAM usage plot after building
#   --nuke        Erase flash, pristine build, and flash mcuboot + app

if [[ "$*" == *"--help"* || "$*" == *"-h"* ]]; then
    cat << 'EOF'
Build script for ESP32-S3 DevKit C

Usage:
  ./build.zsh                 # Build, flash, and monitor
  ./build.zsh --init          # Set up west, projects, and Python dependencies
  ./build.zsh --no-flash      # Build only, skip flashing
  ./build.zsh --no-monitor    # Build and flash, skip monitoring
  ./build.zsh --no-build      # Skip building the image and just flash the existing build
  ./build.zsh --sim           # Build for native_sim instead of ESP32
  ./build.zsh --pristine      # Pristine build before flashing
  ./build.zsh --ram-report --no-flash # Build and report RAM usage without flashing
  ./build.zsh --ram-plot --no-flash # Build and plot RAM usage without flashing
  ./build.zsh --nuke          # Erase flash, pristine build, and full-chain flash
  ./build.zsh --help          # Show this help message

Options:
  --init        Set up west, projects, and Python dependencies, then exit
  --no-flash    Skip flashing the device after build
  --no-monitor  Skip launching serial monitor after flashing
  --no-build    Skip building the image and just flash the existing build
  --sim         Build for native_sim instead of esp32s3
  --pristine    Run a pristine build
  --ram-report  Print application RAM usage after building
  --ram-plot    Generate application RAM usage plot after building
  --nuke        Erase flash, pristine build, and flash mcuboot + app
  --help, -h    Show this help message
EOF
    exit 0
fi

CURRENT_DIR=$(pwd)
cd "$(git rev-parse --show-toplevel)" || exit

activate_venv() {
    local venv_dir="$PWD/.venv"
    if [[ ! -f "$venv_dir/bin/activate" ]]; then
        echo "Error: .venv activation script not found. Run ./scripts/build.zsh --init." >&2
        if [[ -e "$venv_dir" ]]; then
            echo "If .venv already exists, move it aside or remove it first." >&2
        fi
        return 1
    fi
    # shellcheck source=/dev/null
    source "$venv_dir/bin/activate" || return 1
    if [[ -z "$VIRTUAL_ENV" || "${VIRTUAL_ENV:A}" != "${venv_dir:A}" || ! -x "$venv_dir/bin/python" ]]; then
        echo "Error: .venv is broken or was created at a different path." >&2
        echo "Move it aside or remove it, then run ./scripts/build.zsh --init again." >&2
        return 1
    fi
}

for arg in "$@"; do
    if [[ "$arg" == "--init" ]]; then
        if [[ ! -e .venv ]]; then
            python3 -m venv .venv || exit 1
        fi
        activate_venv || exit 1
        python -m pip install west || exit 1
        west update || exit 1
        west packages pip --install || exit 1
        west blobs fetch hal_espressif || exit 1
        exit 0
    fi
done

activate_venv || exit 1

FLASH_PORT="${ESPTOOL_PORT:-/dev/ttyACM1}"

RAM_TARGETS=()
if [[ "$*" == *"--ram-report"* ]]; then
    RAM_TARGETS+=(ram_report)
fi
if [[ "$*" == *"--ram-plot"* ]]; then
    RAM_TARGETS+=(ram_plot)
fi

run_ram_targets() {
    local target
    for target in "${RAM_TARGETS[@]}"; do
        west build "$@" -t "$target" || return 1
    done
}

PRISTINE_ARGS=()
if [[ "$*" == *"--pristine"* ]]; then
    PRISTINE_ARGS=(--pristine=always)
fi

if [[ "$*" == *"--nuke"* ]]; then
    PRISTINE_ARGS=(--pristine=always)
fi

if [[ "$*" == *"--sim"* ]]; then
    if [[ "$*" == *"--nuke"* ]]; then
        echo "Error: --nuke is only supported for ESP32-S3 builds (not --sim)."
        exit 1
    fi
    west build "${PRISTINE_ARGS[@]}" app --build-dir build/native_sim -b native_sim -- -DCMAKE_EXPORT_COMPILE_COMMANDS=ON || exit 1
    run_ram_targets --build-dir build/native_sim || exit 1
else
    if [[ "$*" == *"--nuke"* ]]; then
        west build --sysbuild "${PRISTINE_ARGS[@]}" app --build-dir build/esp32s3_devkitc -b esp32s3_devkitc/esp32s3/procpu -- -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
        # shellcheck disable=SC2181
        [[ $? -eq 0 ]] || exit 1

        run_ram_targets --build-dir build/esp32s3_devkitc --domain app || exit 1

        MCUBOOT_BIN="build/esp32s3_devkitc/mcuboot/zephyr/zephyr.bin"
        APP_SIGNED_BIN="build/esp32s3_devkitc/app/zephyr/zephyr.signed.bin"

        [[ -f "$MCUBOOT_BIN" ]] || {
            echo "Error: MCUboot image not found at $MCUBOOT_BIN"
            exit 1
        }
        [[ -f "$APP_SIGNED_BIN" ]] || {
            echo "Error: Signed app image not found at $APP_SIGNED_BIN"
            exit 1
        }

        python -m esptool \
          --port "$FLASH_PORT" \
          --before default-reset \
          --after hard-reset \
          erase-flash || exit 1

        python -m esptool \
          --port "$FLASH_PORT" \
          --baud 921600 \
          --before default-reset \
          --after hard-reset \
          write-flash -u \
          --flash-mode dio \
          --flash-freq 80m \
          --flash-size 16MB \
          0x0 "$MCUBOOT_BIN" \
          0x20000 "$APP_SIGNED_BIN" || exit 1

        if [[ "$*" != *"--no-monitor"* ]]; then
            tio "$FLASH_PORT" -b 115200
        fi
    else
        if [[ "$*" != *"--no-build"* ]]; then
            west build --sysbuild "${PRISTINE_ARGS[@]}" app --build-dir build/esp32s3_devkitc -b esp32s3_devkitc/esp32s3/procpu -- -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
            # shellcheck disable=SC2181
            [[ $? -eq 0 ]] || exit 1
        fi
        run_ram_targets --build-dir build/esp32s3_devkitc --domain app || exit 1
        if [[ "$*" != *"--no-flash"* ]]; then
            west flash --build-dir build/esp32s3_devkitc || exit 1
            if [[ "$*" != *"--no-monitor"* ]]; then
                tio "$FLASH_PORT" -b 115200
            fi
        fi
    fi
fi

cd "$CURRENT_DIR" || exit
