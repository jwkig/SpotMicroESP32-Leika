# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

Leika is the firmware, web app and simulation for SpotMicro-style quadrupeds on the ESP32, ESP32-S3 and ESP32-P4.
One firmware per board serves three robot variants (`SPOTMICRO_ESP32`, `SPOTMICRO_ESP32_MINI` "Spot Pico", `SPOTMICRO_YERTLE`), chosen at runtime as a robot setting.

- `esp32/` - the firmware: C++ on ESP-IDF, built with PlatformIO (`platformio.ini` at the root). The source of truth for motion.
- `app/` - the SvelteKit web controller: hosted on GitHub Pages and embedded in the firmware.
- `simulation/` - MuJoCo simulation, residual-gait RL and the Python `Robot` client, managed with `uv`.
- `platform_shared/` - the protobuf schema shared by all three, compiled by nanopb (firmware), ts-proto (app) and grpcio-tools (simulation). Generated code is gitignored.

The documentation in `docs/` is kept current; start from `docs/readme.md`.
`docs/software_description.md` describes the firmware's tasks, sensors and servo output, `docs/motion_system.md` the modes and gaits, `docs/websocket.md` and `docs/api.md` the protocol, and `docs/connectivity.md` the browser constraints that decide every transport (read it before proposing a connection flow).
`docs/6_developing.md` lists the checks CI runs, per part.

## Commands

Firmware (from the root):

```sh
pio run -e esp32-s3-n8r2                 # build one env; see platformio.ini for the others
pio run -e esp32-s3-n8r2 -t upload       # build and flash

# Host tests need the nanopb submodule, a C++20 compiler ($CXX or g++) and generated headers; the first two commands write those
uv run --with protobuf --with grpcio-tools python esp32/scripts/compile_protos.py
uv run --with protobuf --with grpcio-tools python esp32/scripts/pack_animations.py   # also after changing a clip in animations/
uv run --with pytest pytest -q esp32/test/scripts esp32/test/host
uv run --with pytest pytest -q esp32/test/host -k walk_state_test    # one host test program
```

A new host test program must be added to `PROGRAMS` in `esp32/test/host/test_host_programs.py`, with the sources it links, or it never runs.
CI also fails a build whose static RAM outgrows `esp32/static_ram_budget.json`; a change that needs more raises the budget in the same commit and says why there.

Every firmware build compiles the protos and builds the embedded app, so it needs nanopb (`git submodule update --init --recursive`), `protoc` on `PATH` and Node with pnpm.
`esp32/include/secrets.h` is gitignored; the first build creates it from `secrets.example.h`, and a build fails when it lacks a define the example has.
The generated `sdkconfig.<env>` files keep explicit "is not set" lines that override a later `sdkconfig.defaults` entry; delete the generated file after changing the defaults.

App (from `app/`):

```sh
pnpm install && pnpm proto
pnpm dev                 # Vite on port 5173
pnpm check               # svelte-check
pnpm test                # unit tests once (pnpm test:unit watches)
pnpm exec vitest run tests/unit/<file>.spec.ts   # one test file
pnpm lint                # prettier --check and eslint (pnpm format rewrites with Prettier)
```

Simulation (from `simulation/`):

```sh
uv sync && uv run python gen_protos.py
uv run pytest -q                                # all tests
uv run pytest -q tests/test_gait.py             # one file (-k <name> for one test)
uv run python virtual_robot.py --port 8765      # a robot on this computer, from the firmware's own C++
uv run python release_smoke.py localhost:8765   # the pre-release check, against it or a real robot's address
```

The virtual robot needs the same compiler and nanopb headers as the host tests.
To try the app without hardware, run it and connect the app from `pnpm dev` to the address `localhost:8765`; it leaves out WiFi, the web server, I2C timing and FreeRTOS scheduling.

After changing a `.proto`, regenerate for all three parts (`compile_protos.py`, `pnpm proto`, `gen_protos.py`), then update the wire golden from the root and commit it with the change:

```sh
uv run --with protobuf --with grpcio-tools python platform_shared/wire_golden.py   # CI runs it with --check
```

## Things that must stay in sync

- The firmware's gait and kinematics have two ports: TypeScript in `app/src/lib/simulation/firmware/` (the app's simulation) and NumPy in `simulation/src/robot/firmware_gait.py`.
  Both are pinned to traces the firmware itself produces (`esp32/test/host/export_firmware_traces.py`, run in `firmware-port-tests.yml`); change the motion code and regenerate the traces in the same change.
  The app's animation player (`app/src/lib/animation/player.ts`) is pinned the same way by `export_animation_traces.py`, and the simulation's goal controller (`simulation/src/robot/firmware_goal.py`) by `export_goal_trace.py`.
- Enums and message tags cross the wire by number, and the app on Pages may meet older firmware: never renumber or reuse a tag; retire it with `reserved` in `message.proto`.
  `platform_shared/ADDING_PROTO_FILES.md` covers new files; give every string, bytes or repeated field a size in the `.options` file, or nanopb makes it a callback.
- Every server-to-client topic of the `Message` oneof is listed with its kind, state or stream, in `platform_shared/topics.json`; the firmware's table (`esp32/include/communication/topics.h`) and the app's (`app/src/lib/transport/topics.ts`) are tested against it, and a state topic needs a snapshot in `main.cpp`'s `TOPICS` and in the virtual robot's.
- The variant dimensions exist in the firmware (`KIN_CONFIG_*` in `esp32/include/kinematics.h`) and the app (`app/src/lib/kinematics-variants.ts`); a unit test compares them.
- The body frame, the leg numbering and every sign of the sticks, the body pose, the odometry and the goals are stated in `docs/conventions.md` and held in `platform_shared/sign_convention.json`, which the firmware's host test, the simulation's and the app's tests each assert; a change of sign changes the fixture and all three copies together.
- Hexapod (`../Hexapod`) is the sibling project on the same stack; a feature proven in one is ported to the other rather than redesigned.

## Firmware architecture in brief

- The control task (core 1, priority 5, 100 Hz) owns the motion state: it takes the newest input, mode and gait from `MotionInbox` once per tick, runs the motion state and the inverse kinematics, and writes all servos in one I2C burst.
- The sensor task (core 1, priority 4) reads the IMU and the slower sensors and runs bus work the socket queues.
- The service task brings up WiFi, the access point, mDNS and `esp_http_server`, and sends broadcasts and telemetry batches.
- Socket handlers never touch motion state directly; they post to the inbox. Telemetry leaves the control task through a lock-free ring.
- Every app link (WebSocket, USB serial, Bluetooth LE) is a `CommAdapterBase` (`esp32/include/communication/comm_base.hpp`) carrying the same protobuf `Message`: topic subscriptions, plus correlated requests and responses.
  `main.cpp` wires the handlers and the `TOPICS` table to all of them; `docs/serial.md` and `docs/bluetooth.md` say what those links leave out.
- Settings are protobuf files in `/config` on LittleFS, each owned by a stateful service (`esp32/include/template/`) that validates writes; its update handlers push the new value to subscribers.

## App and simulation architecture in brief

- `app/src/lib/stores/socket.ts` is the app's connection to the robot, over any `ITransport` (`app/src/lib/transport/`: WebSocket, Bluetooth, serial).
  Send requests with `robotRequest` (`app/src/lib/robot-request.ts`), follow state topics as stores with `watch` (`app/src/lib/robot/watch.ts`) and streams with the socket's `on`.
- The controls go through `app/src/lib/stores/drive.ts`, which routes them to the real robot or to the browser's own MuJoCo simulation (`app/src/lib/simulation/robot-sim.ts`).
- The build the firmware embeds (`pnpm build:embedded`) leaves out the 3D view and the simulation to save flash; guard such code with `HAS_3D_VIEW` (`app/src/lib/build-flags.ts`).
- The Python `Robot` (`simulation/src/leika/`) has the same calls for its simulation and real backends, the real one over WiFi or serial.
- The RL policy (`simulation/src/envs/`, `train_mj.py`) learns small foot corrections on top of the NumPy firmware gait, so a zero action is the firmware's gait; `export_policy.py` writes a trained one as a firmware header.

## Conventions

- Commit messages are one line, a gitmoji and a present-tense verb: `✨ Adds ...`, `🐛 Fixes ...`.
- C++ formatting follows `esp32/.clang-format`; the app follows Prettier and ESLint.
- Tests run in CI per part: `firmware-port-tests.yml`, `frontend-tests.yml`, `simulation-tests.yml`, `proto-build.yml`, `embedded-build.yml`.

## My build

Notes on this robot and planned firmware work (in Russian): @MY_BUILD.md
