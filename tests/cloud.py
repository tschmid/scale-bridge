"""Exercise the production Garmin state machine offline. Requires ESP-IDF cJSON, libcrypto and C++17."""

import os
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parent
cjson = Path(os.environ["IDF_PATH"]) / "components/json/cJSON"
with tempfile.TemporaryDirectory() as tmp:
    out = Path(tmp)
    (out / "mbedtls").mkdir()
    (out / "freertos").mkdir()
    for name in (
        "freertos/FreeRTOS",
        "freertos/task",
        "esp_timer",
        "esp_system",
        "esp_http_client",
        "esp_crt_bundle",
        "mbedtls/base64",
        "mbedtls/sha256",
        "mbedtls/platform_util",
        "esp_random",
    ):
        (out / (name + ".h")).touch()
    subprocess.run(
        ["cc", "-c", str(cjson / "cJSON.c"), "-o", str(out / "json.o")], check=True
    )
    prefix = Path(os.environ.get("OPENSSL_PREFIX", "/opt/homebrew/opt/openssl@3"))
    flags = (
        ["-I" + str(prefix / "include"), "-L" + str(prefix / "lib")]
        if prefix.exists()
        else []
    )
    subprocess.run(
        [
            "c++",
            "-std=c++17",
            "-Wall",
            "-Wextra",
            "-I" + tmp,
            "-I" + str(cjson),
            str(root / "cloud.cpp"),
            str(out / "json.o"),
            *flags,
            "-lcrypto",
            "-o",
            str(out / "test"),
        ],
        check=True,
    )
    subprocess.run([str(out / "test")], check=True)
