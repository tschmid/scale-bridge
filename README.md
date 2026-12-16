# Scale Bridge

> Scale Bridge was **100% vibe coded**.

Send weigh-ins from a RENPHO Elis 1 **ES-CS20M** to Garmin Connect using one ESP32-S3. The board connects to the scale over Bluetooth, picks a household profile by weight, and uploads over Wi-Fi. A local HTTPS dashboard handles setup, account linking and review. After setup the board needs only power and network access.

```text
RENPHO scale ── Bluetooth LE ──▶ ESP32-S3 ── HTTPS ──▶ Garmin Connect
                                 │
                          local dashboard
```

This project uses an **unofficial Garmin integration**. Garmin can change sign-in or upload behavior. Each person signs in with their own Garmin account.

## What you need

- ESP32-S3 with **16 MB flash and 8 MB octal PSRAM**, a USB data cable and a power supply.
- A compatible ES-CS20M. This firmware handles QN basic 11-byte live measurements on the `FF:03:00` Bluetooth address family using service `FFF0`. Other RENPHO models and protocol variants are untested.
- A 2.4 GHz WPA2 or WPA3 personal network, local mDNS, DNS, network time and internet access to Garmin.
- ESP-IDF 5.5.6 with the ESP32-S3 toolchain, Python 3.11 or newer, and a browser. The component manager installs the pinned mDNS component.

## Build a new board

Start in the repository root with the ESP-IDF environment active. Use an empty **private directory outside this checkout** for each board. Keep a secure backup. The example puts the Python tools outside the ESP-IDF environment.

```sh
export SB_PRIVATE="$HOME/.config/scale-bridge/board-1"
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python prepare.py "$SB_PRIVATE"
idf.py -D SB_TIMEZONE=UTC0 build
```

The default time zone is UTC. For local Garmin calendar dates and age calculations, replace `UTC0` with the POSIX rule for your region, such as `'EST5EDT,M3.2.0,M11.1.0'`. The browser displays timestamps in its own time zone.

Set `PORT` to the serial port of the intended board. Back up any existing firmware before flashing. Use a blank board with the specified flash layout. This command replaces its firmware.

```sh
idf.py -p "$PORT" flash monitor
```

Use a separate build directory per board when building for multiple devices. Never share a build directory across device identities. Keep the keys, setup sheet, QR code, compiled binaries and updates private.

## Connect and pair

1. Scan `$SB_PRIVATE/Setup.png` with a phone to join **Scale Bridge Setup**. The password is also in `Setup.txt`. If the Wi-Fi sign-in window stays closed, open [the setup page](http://192.168.4.1) while on that network.
2. Select your home network, enter its password and choose **Save & connect**. Use **Rescan** or enter a hidden network manually. Rejoin home Wi-Fi.
3. Check the SHA-256 fingerprint of `scale-standalone.crt` against `Setup.txt` and trust this device certificate for `scale-standalone.local` on the browser device. See [certificate setup](docs/operations.md#certificate-setup). The private setup network accepts only Wi-Fi settings.
4. Open [the local dashboard](https://scale-standalone.local/) over verified HTTPS. Enter the one-time code from `Setup.txt` and create an administrator password of at least 12 characters.
5. Choose **Pair a scale**. Wake your scale nearby, wait for its Bluetooth address to appear under **Device**, then select it. Choose kilograms or pounds here.
6. In **People**, add a profile for each person. Set distinct inclusive weight ranges. For each profile, choose **Link Garmin** and let the account owner sign in privately. Complete any verification prompt within five minutes. The administrator signs back in between people.

## Start syncing

Choose **Home → Start collecting** after the clock synchronizes. Uploads initially stay paused. Take a reading, check its time and assigned person in **History**, and move any incorrect match to **Review**. **Enable uploads** sends eligible queued readings and turns on automatic sync. Check the first entry in Garmin Connect.

| At weigh-in | What happens |
| --- | --- |
| Exactly one active range matches | The board queues the reading for that person. |
| No range or multiple ranges match | The administrator can assign or discard it in Review. |
| The matching profile has no Garmin link | The reading stays queued until the account is linked. |
| The upload result is unclear | The board checks Garmin history before offering a manual retry. |

A guest inside a matching weight range can be mistaken for a household member. Pause uploads before guests use the scale. The board supports six profiles and 192 saved readings. [Managing the queue and troubleshooting](docs/operations.md) covers storage limits, offline use, account recovery and signed updates.

### Measurements

The scale reports weight and electrode resistance. The dashboard shows **Ω** when it captures a usable sensor reading. With a valid profile, the board estimates body fat, body water, bone mass, skeletal muscle mass, basal metabolic rate and BMI. It uploads those fields with weight in a FIT file. Garmin may display a subset. Resistance stays local.

When resistance is missing or outside 150–1200 Ω, or a calculation cannot be made, the board sends weight alone. It never substitutes a guessed resistance. Follow [RENPHO's guidance](https://renpho.com/pages/faq-for-renpho-health-app) for scale use. Estimates may differ from RENPHO Health.

## Development

Run [the offline tests](tests/README.md) before flashing. The firmware lives in [main](main). The Bluetooth client handles notifications and commands, the queue stores encrypted readings, and the Garmin client checks account identity before each upload. The dashboard and portal are served entirely from the board.

## License

Scale Bridge is available under the [MIT License](LICENSE).

Protocol, calculation and FIT references include [renpho-escs20m](https://pypi.org/project/renpho-escs20m/0.8.0/) and [python-garminconnect](https://github.com/cyberjunky/python-garminconnect). Their [RENPHO library license](LICENSE-renpho) and [Garmin library license](LICENSE-garminconnect) are included.
