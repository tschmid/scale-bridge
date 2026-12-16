# Operating Scale Bridge

## Certificate setup

The board serves [the dashboard](https://scale-standalone.local/) over HTTPS. Connect to the same local network using mDNS. A guest network, client isolation or a VLAN boundary can block discovery. Only one board with this hostname should be active on a network. Keep the dashboard on the local network.

Each board has a self-signed server certificate. On the computer that generated the private files, compare its SHA-256 fingerprint to the one in `Setup.txt`.

```sh
openssl x509 -in "$SB_PRIVATE/scale-standalone.crt" -noout -fingerprint -sha256 -dates
```

On macOS, after verifying the fingerprint, use the following commands to trust this certificate for this one hostname in your login keychain and verify it.

```sh
security add-trusted-cert -r trustRoot -p ssl -s scale-standalone.local \
  -k "$HOME/Library/Keychains/login.keychain-db" "$SB_PRIVATE/scale-standalone.crt"
security verify-cert -c "$SB_PRIVATE/scale-standalone.crt" -p ssl -s scale-standalone.local
```

On other systems use a browser or trust store that supports trusting a specific self-signed server certificate. Copy only the public certificate when setting up additional browsers. Check its fingerprint on the destination. Never enter credentials through a certificate warning. The certificate lasts one year. Replace the TLS certificate and key before expiry, retaining the storage key and signing key. Verify the new certificate again on each device.

## Wi-Fi and collection

If the popup is missing, join **Scale Bridge Setup** and open [the Wi-Fi form](http://192.168.4.1) in a browser. If joining home Wi-Fi fails for about 35 seconds, the board starts its setup access point. With saved settings it retries after five minutes. Use **Rescan** to update the list. The board redirects HTTP connectivity checks only on the setup network.

To change Wi-Fi while the board is running on the home network, hold BOOT for six seconds and release. The board pauses collection and uploads, clears Wi-Fi and restarts setup. The administrator password, profiles, sessions and history are preserved.

The receiver waits for network time after each boot. Once synchronized, it can collect during network interruptions while powered. It connects to the selected scale during a live weigh-in. It does not collect historical readings from the scale. Close other apps connected to the scale if a reading is missing.

## Queue and account management

- **Standby** stops collection and uploads. **Pause uploads** keeps collection running.
- **People** supports six profiles. A paused profile cannot receive new matches or upload. Editing a profile activates it. Earlier readings retain their calculated values.
- **Move to review** removes a queued assignment. Assigning it again recalculates values using the selected profile. Unassigned readings can also be discarded.
- **Checking** means the board is confirming delivery. It writes this status before sending, so rebooting during an upload does not immediately send another copy.
- **Check Garmin** means three history checks failed to confirm the reading. Check the original time and weight in the owner's Garmin history. Choose **Already in Garmin** if present, or **Missing · Retry** if absent. Delayed history can still cause a duplicate after a manual retry.
- The board suppresses nearly identical readings within 15 seconds. It reuses sent and discarded slots. If all 192 slots hold unresolved readings, resolve them before taking another measurement.
- **Reconnect** must use the original Garmin identity. **Unlink** removes the local session and retains the identity binding. Check Wi-Fi and time if Garmin refuses a connection. A rate limit or a changed API may require waiting or updating the firmware.

## Privacy

The administrator can see every profile and reading. The dashboard allows one active session. Administrator sessions last 30 minutes. Linking ends that session and allows up to 10 minutes for the owner to sign in. Enter Garmin verification codes within five minutes.

The board stores renewable Garmin sessions, which may grant broader account access. It does not save Garmin passwords. Records use AES-256-GCM. The storage key and TLS key are compiled into the firmware. Someone with a flash dump or update file could recover them. This project does not enable hardware flash encryption or secure boot.

Keep `SB_PRIVATE`, build output, flash backups, setup QR codes and signed updates confidential. Never post credentials, verification codes, health records or keys in an issue.

## Signed updates

Keep the same device directory, time zone and build directory. Do not regenerate keys. In an activated ESP-IDF shell, build the application and sign the binary.

```sh
idf.py build
.venv/bin/python prepare.py "$SB_PRIVATE" build/scale_standalone.bin
```

Choose **Home → Standby**, then **Device**, select the private `update.sbu` and choose **Install update**. Leave the board powered through the restart. The board checks the RSA signature before writing the inactive application slot. The bootloader supports rollback before startup confirmation. Signing does not encrypt the image. Verify your profiles, restart collection and review queued readings before enabling uploads.
