# Working on Scale Bridge

Keep the bridge standalone. The ESP32-S3 handles Bluetooth, the local dashboard, storage and Garmin sync. Normal use requires no companion app, NAS or hosted relay.

## Where to start

- `main/app.cpp` handles startup and connectivity. `main/ble.cpp` talks to the scale.
- `main/core.hpp` decodes readings, matches profiles, calculates measurements and encodes FIT files.
- `main/store.cpp` persists encrypted state. Hold `gate` when calling `save()` and handle failure, which restores the last saved state.
- `main/garmin.cpp` manages sign-in, uploads and history checks. `main/binding.hpp` verifies account identity.
- `main/portal.*` and `main/setup.html` handle Wi-Fi setup. `main/web.cpp` serves the web routes and `main/index.html` provides the dashboard.

## Preserve these behaviors

- Assign automatically only when exactly one active profile matches. Keep other readings in Review. Send weight alone when electrode resistance is unusable.
- Preserve account bindings across reconnects and upgrades. Persist `Checking` before sending a reading. If delivery is uncertain, check Garmin history before allowing a manual retry.
- Keep credentials, sessions, setup codes, QR images and real health data out of logs, fixtures and commits. Firmware binaries and signed updates contain device secrets.

## Verify changes

Use [the offline tests](tests/README.md) with fictional data. Run the core and reference tests for measurement or FIT changes, the mock Garmin tests for sync changes, and the portal and dashboard tests for UI changes. Add a regression test when fixing a bug.

For firmware changes, follow the [build guide](README.md#build-a-new-board) with a disposable `SB_PRIVATE` outside the checkout and a separate build directory. For an existing board, preserve its keys, time zone and stored data. Follow [signed updates](docs/operations.md#signed-updates).

Only flash a board or send a live Garmin upload when the user has authorized it. Report which checks ran and distinguish simulated results from hardware tests.
