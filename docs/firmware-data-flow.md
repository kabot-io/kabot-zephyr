<!--
SPDX-License-Identifier: Apache-2.0
SPDX-FileCopyrightText: Copyright The Kabot Project Contributors
-->

# Firmware Data Flow

This document describes the current firmware data path after migration to the `Control` protobuf message.

Implementation tutorial:

- For a step-by-step guide to adding real sensor state fragment publishers (and extending `State` end-to-end), see [real-sensor-publisher-tutorial.md](real-sensor-publisher-tutorial.md).

See also:

- [README.md](../README.md)
- [README.md](README.md)
- [robot-discovery-and-binding-spec.md](robot-discovery-and-binding-spec.md)

## Overview

The firmware uses UDP ingress and zbus-based loose coupling.

The architecture follows a single machine-mirror duplex backbone:

- Control ingress backbone: UDP -> `control_service` -> `control_channel` -> control-focused subscribers.
- State egress backbone: fragment publishers -> `state_channel` -> aggregate machine mirror -> periodic egress.
- Fragment workers (publishers/subscribers) own only their small `Control`/`State` portions and stay decoupled by channels.

- Network ingress: UDP socket receives binary protobuf datagrams.
- Decode: payload is decoded as `Control` (nanopb).
- Internal transport: decoded data is validated and published through zbus.
- Actuation: subscriber reads zbus message and applies motor effort.

## Ingress Pipeline (Control)

1. UDP packet arrives on configured control port (`30010`).
2. `control_service` decodes datagram as `Control`.
3. `control_channel_validator` validates normalized effort bounds:
   - `control.effort.state.x`
   - `control.effort.state.y`
4. Valid message is published on `control_channel` zbus channel.
5. `effort_subscriber` reads channel message and calls motor driver:
   - left motor effort <- `control.effort.state.x`
   - right motor effort <- `control.effort.state.y`

## Channel Architecture

Current internal channels:

- `control_channel`
  - Carries decoded and validated `Control` messages from UDP ingress.
  - Main consumers: motor actuation path and effort state publisher.
- `state_channel`
  - Carries partial `State` updates from producers.
  - Current producers: effort state publisher plus simulated and/or real IMU,
    magnetometer, distance, dual-light, and triple-current publishers (selected by Kconfig).
- `state_egress_channel`
  - Carries periodically published merged `State` snapshots.
  - Consumed by UDP egress transport sender.

## State Update Policy

Target policy (agreed architecture):

- Each producer publishes partial state updates with producer-owned timestamps.
- State merge updates only fields whose incoming timestamp is newer than or equal to the stored timestamp.
- A periodic publisher emits combined state to egress transport.

Current implementation in this phase:

- `effort_state_publisher` subscribes to `control_channel`.
- On each control message, it captures effort values and stamps them with firmware uptime,
  and publishes a partial `State` update to `state_channel`.
- `sim_imu_publisher` runs periodically and publishes both
  `linear_acceleration` and `angular_velocity` with the same stamp and frame.
- `sim_magnetometer_publisher` runs periodically and publishes `magnetic_field`
  when simulated magnetometer mode is enabled.
- `magnetometer_publisher` runs periodically and publishes `magnetic_field`
  when the real MMC56X3 publisher is enabled.
- `encoder_publisher` targets one paired PCNT capture every 10 ms on ESP32-S3.
  It retains the wrapped rotation channel and uses accumulated counts for
  `motor_position` (continuous radians from the first capture) and `motor_velocity`
  (rad/s). Unit 0 is left (`x`), unit 1 right (`y`). Each velocity update uses
  the capture nearest `CONFIG_KABOT_MOTOR_VELOCITY_WINDOW_MS` (40 ms) ago and
  divides by the actual elapsed time. During warm-up it uses the oldest available
  capture. Set the window to the sampling period for single-interval estimates.
  Both use the `motors` frame and sample time in ms. Incomplete pairs and repeated
  timestamps are skipped. The first sample and gaps over three periods update
  position only. Native simulation without encoders omits both fields.
  Verify one forward output turn gives +2 pi radians per side (currently 4172
  counts per revolution) before using the readings for feedback.
- `sim_distance_publisher` publishes `distance_left`, `distance_center` and
  `distance_right` together. On ESP32-S3 each VL53L0X has its own worker.
  The first fetches run one at a time to assign addresses 0x30, 0x31 and 0x32.
  An initialization failure disables that worker until reboot. If XSHUT cannot
  isolate the failed sensor, no further address assignments are attempted.
  Subsequent measurements overlap. Each valid sample is timestamped separately
  and capped at 2.0 m. Failed reads and invalid range statuses leave the previous
  value and timestamp unchanged.
- `light_publisher` runs periodically and publishes valid
  `light_left` and/or `light_right` fields when the real dual LTR329 publisher is enabled.
  Invalid conversion samples are skipped (no fallback spike values are published).
- `sim_current_publisher` runs periodically and publishes
  current, bus voltage, and power for left/right/supply when simulated current mode is enabled.
- `current_publisher` runs periodically and publishes
  current, bus voltage, and power for left/right/supply when the real INA219 publisher is enabled.
- `state_aggregator_listener` is notified synchronously on `state_channel` publishes and
  merges incoming partial updates into the cached aggregate using update-if-newer-or-equal by field.
- `state_periodic_publisher` periodically requests a full snapshot from the aggregator cache
  and publishes it to `state_egress_channel`.
- `state_udp_sender` encodes snapshots from `state_egress_channel` and sends UDP.

Merge comparator details:

- For each optional field (`effort`, `linear_acceleration`, `angular_velocity`, `magnetic_field`, `distance_left`, `distance_center`, `distance_right`, `light_left`, `light_right`, `current_left`, `bus_voltage_left`, `power_left`, `current_right`, `bus_voltage_right`, `power_right`, `current_supply`, `bus_voltage_supply`, `power_supply`),
  replacement requires an incoming field header with a timestamp.
- If the cached field is missing, incoming replaces it.
- If cached and incoming fields are both stamped, incoming replaces cached when
  `incoming_stamp >= cached_stamp`.
- This tie-accepting behavior intentionally allows last-writer-wins on equal timestamps.

## Frame IDs and Refresh Rates

Default frame IDs:

- top-level `State.header.frame_id`: `base_link`
- `State.effort.header.frame_id`: `motors`
- `State.linear_acceleration.header.frame_id`: `imu`
- `State.angular_velocity.header.frame_id`: `imu`
- `State.magnetic_field.header.frame_id`: `mag`
- `State.distance_left.header.frame_id`: `tof_left`
- `State.distance_center.header.frame_id`: `tof_center`
- `State.distance_right.header.frame_id`: `tof_right`
- `State.light_left.header.frame_id`: `light_left`
- `State.light_right.header.frame_id`: `light_right`
- `State.current_left.header.frame_id`: `current_left`
- `State.bus_voltage_left.header.frame_id`: `current_left`
- `State.power_left.header.frame_id`: `current_left`
- `State.current_right.header.frame_id`: `current_right`
- `State.bus_voltage_right.header.frame_id`: `current_right`
- `State.power_right.header.frame_id`: `current_right`
- `State.current_supply.header.frame_id`: `current_supply`
- `State.bus_voltage_supply.header.frame_id`: `current_supply`
- `State.power_supply.header.frame_id`: `current_supply`

Default publisher refresh rates (current config defaults):

- IMU publisher (`linear_acceleration` + `angular_velocity`): 10 Hz (`100 ms`)
- Magnetometer publisher (`magnetic_field`): 5 Hz (`200 ms`)
- ESP32-S3 motor sampling and aggregate UDP egress target 100 Hz (`10 ms`).
- ESP32-S3 distance workers target 25 Hz (`40 ms`).
  Count distinct sensor timestamps, not packets, to measure actual sampling rates.
- Light publisher (`light_left` + `light_right`): 2 Hz (`500 ms`)
- Current publisher (`current/bus_voltage/power` left/right/supply): 50 Hz (`20 ms`)

## Ports

- Control ingress UDP port: configurable (`CONFIG_KABOT_CONTROL_INGRESS_PORT`, default `30010`).
- State egress destination port:
  - fallback/default: `CONFIG_KABOT_STATE_EGRESS_PORT` (default `30011`)
  - active runtime: last accepted `Bonjour.hmi_port`.
- Discovery UDP port: configurable (`CONFIG_KABOT_DISCOVERY_PORT`, default `30012`).

## Key Modules

- [app/src/control/control_service.c](../app/src/control/control_service.c)
  - UDP socket setup, receive, decode, and publish.
- [app/src/control/discovery_service.c](../app/src/control/discovery_service.c)
  - UDP Bonjour discovery receive path.
  - Discover-only (`claim=false`) and claim (`claim=true`) behavior split.
  - Last-claim-wins takeover for active state egress destination.
  - Bonjour response encode/send with robot identity metadata.
- [app/src/system/robot_settings.c](../app/src/system/robot_settings.c)
  - Settings-backed robot identity (`serial`, `human_name`) and active HMI endpoint.
  - Fallback defaults from Kconfig and runtime getters/setters for other modules.
- [app/src/zbus/channels/control_channel.c](../app/src/zbus/channels/control_channel.c)
  - zbus channel definition and message validator.
- [app/src/zbus/control/effort_subscriber.c](../app/src/zbus/control/effort_subscriber.c)
  - message consume and motor driver actuation.
- [app/src/zbus/state/state_udp_sender.c](../app/src/zbus/state/state_udp_sender.c)
  - Runtime-resolved destination target, refreshed from robot settings.
  - Egress is blocked until runtime claim has been accepted.
- [app/protos/state_control_msg.proto](../app/protos/state_control_msg.proto)
  - protobuf schema for `Control`, `State`, `Bonjour`, and `BonjourResponse`.

## Discovery and Dynamic Egress Binding

Implemented behavior:

1. Robot listens on discovery UDP port.
2. HMI sends protobuf `Bonjour` with:
  - `hmi_port`
  - `claim`
3. Robot extracts sender IPv4 from UDP source address and combines it with `hmi_port`.
4. If `claim=false`, robot responds without changing active egress target.
5. If `claim=true`, robot applies takeover policy (last accepted claim wins).
6. On `claim=true`, robot persists endpoint in settings keys:
   - `kabot/net/hmi_ip`
   - `kabot/net/hmi_port`
7. Robot replies with `BonjourResponse` containing:
   - `serial`
   - `human_name`
   - `control_port`
   - `firmware_version`
  - `is_claimed`
  - `claimed_by_ip`

Identity persistence keys:

- `kabot/id/serial`
- `kabot/id/human_name`

Fallback behavior:

- If settings are unavailable, runtime defaults are loaded from Kconfig.
- If no persisted HMI endpoint exists, fallback egress target comes from:
  - `CONFIG_KABOT_STATE_EGRESS_HOST`
  - `CONFIG_KABOT_STATE_EGRESS_PORT`
- Regardless of loaded endpoint values, state UDP sender starts transmitting only after a
  runtime `claim=true` Bonjour is accepted.

## Why zbus Here

- Keeps transport handling independent from actuation logic.
- Makes future transport swap (UDP -> zenoh) easier.
- Supports fan-out patterns and future state pipeline composition.

## Current State Path Status

- State schema is defined in `state_control_msg.proto`.
- Periodic state egress path is implemented in this phase.
- Additional producers (IMU/magnetometer/distance/light/current, simulated and/or real by config)
  feed partial updates into `state_channel`.

## Build Notes

- Nanopb source generation currently uses [app/protos/state_control_msg.proto](../app/protos/state_control_msg.proto).
- Legacy `effort_msg.proto` has been removed from source.

## ESP32-S3 RAM Profile Notes

Board profile [app/boards/esp32s3_devkitc_esp32s3_procpu.conf](../app/boards/esp32s3_devkitc_esp32s3_procpu.conf) currently applies
RAM-pressure reductions for Wi-Fi + sensor workloads:

- `CONFIG_MAIN_STACK_SIZE=4096`
- `CONFIG_SHELL_STACK_SIZE=4096`
- `CONFIG_NET_PKT_RX_COUNT=32`
- `CONFIG_NET_PKT_TX_COUNT=32`
- `CONFIG_NET_BUF_RX_COUNT=128`
- `CONFIG_NET_BUF_TX_COUNT=128`
- `CONFIG_NET_MGMT_EVENT_QUEUE_SIZE=8`

SPIRAM-backed Wi-Fi/NET allocation toggles are intentionally unset in this phase:

- `CONFIG_ESP32_WIFI_NET_ALLOC_SPIRAM`
- `CONFIG_ESP_WIFI_HEAP_SPIRAM`

Rationale: keep critical Wi-Fi/NET allocations on internal RAM while diagnosing
flash/NVS cache-stability behavior.

## Expected Host Compatibility

Host HMI should serialize `Control` as:

- `control.effort.state.x` = left effort
- `control.effort.state.y` = right effort

This matches the firmware decode and actuation path described above.
