# Offline tests

Use the Python environment from the [build guide](../README.md). Host tests require a C++17 compiler, ESP-IDF 5.5.6 with `IDF_PATH` exported, and the OpenSSL development headers and libcrypto. Set `OPENSSL_PREFIX` if they are outside system paths or the default Apple Silicon Homebrew installation.

Run from the repository root.

```sh
.venv/bin/python -m pip install -r tests/requirements.txt
mkdir -p build/tests
c++ -std=c++17 -Wall -Wextra tests/core.cpp -o build/tests/core
.venv/bin/python tests/reference.py build/tests/core
c++ -std=c++17 -Wall -Wextra tests/portal.cpp -o build/tests/portal
build/tests/portal
.venv/bin/python tests/cloud.py
```

The tests cover BLE packets, resistance handling, household matching, queue limits, FIT bytes and CRC, 64 composition vectors, captive DNS and network ordering. The cloud test runs the Garmin client against a simulated HTTP transport. It checks MFA isolation, account identity, interrupted uploads and verification after restart.

The browser tests use Playwright and intercept all device requests. They use fictional accounts and networks. Install Playwright locally with Node and npm. Set `CHROME_BIN` to reuse an existing Chromium executable instead of downloading Chromium.

```sh
npm install --no-save --package-lock=false playwright
npx playwright install chromium
node tests/portal.cjs
node tests/dashboard.cjs
```

These cover Wi-Fi setup, manual network entry, the empty dashboard, pairing, profile creation, linking, assignment and enabling uploads. A physical scale and a consenting account owner are needed for a real upload test.
