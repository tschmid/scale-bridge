"""Create one device's private build inputs, or sign an update for that device."""

import argparse
import datetime as dt
import json
import os
import secrets
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives import serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec, padding, rsa

HOST = "scale-standalone.local"
NETWORK = "Scale Bridge Setup"


def private_pem(key):
    return key.private_bytes(
        ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()
    )


def certificate(key):
    now = dt.datetime.now(dt.UTC)
    name = x509.Name([x509.NameAttribute(x509.NameOID.COMMON_NAME, HOST)])
    return (
        x509.CertificateBuilder()
        .subject_name(name)
        .issuer_name(name)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(now - dt.timedelta(days=1))
        .not_valid_after(now + dt.timedelta(days=365))
        .add_extension(x509.SubjectAlternativeName([x509.DNSName(HOST)]), False)
        .add_extension(x509.BasicConstraints(ca=False, path_length=None), True)
        .add_extension(
            x509.ExtendedKeyUsage([x509.oid.ExtendedKeyUsageOID.SERVER_AUTH]), False
        )
        .add_extension(
            x509.SubjectKeyIdentifier.from_public_key(key.public_key()), False
        )
        .add_extension(
            x509.AuthorityKeyIdentifier.from_issuer_public_key(key.public_key()), False
        )
        .sign(key, hashes.SHA256())
    )


def create_device(dest):
    import qrcode

    dest.mkdir(mode=0o700, parents=True, exist_ok=True)
    if any(dest.iterdir()):
        raise SystemExit(
            "This directory is not empty. Reuse the existing inputs for updates."
        )
    if os.name == "posix":
        dest.chmod(0o700)
    key = ec.generate_private_key(ec.SECP256R1())
    signer = rsa.generate_private_key(65537, 2048)
    cert = certificate(key)
    ap = secrets.token_urlsafe(12)
    code = secrets.token_hex(8)
    pub = cert.public_bytes(ser.Encoding.PEM)
    fields = {
        "ap_pass": ap,
        "setup_code": code,
        "client_cert": pub.decode(),
        "tls_key": private_pem(key).decode(),
        "ota_pub": signer.public_key()
        .public_bytes(ser.Encoding.PEM, ser.PublicFormat.SubjectPublicKeyInfo)
        .decode(),
    }
    header = "#pragma once\n" + "".join(
        f"inline constexpr char {name}[]={json.dumps(value)};\n"
        for name, value in fields.items()
    )
    storage = ",".join(map(str, secrets.token_bytes(32)))
    header += f"inline constexpr unsigned char storage_key[]={{ {storage} }};\n"
    (dest / "device.h").write_text(header)
    (dest / "sign.pem").write_bytes(private_pem(signer))
    (dest / f"{HOST.removesuffix('.local')}.crt").write_bytes(pub)
    # Both the fixed SSID and URL-safe generated password avoid Wi-Fi QR delimiters.
    qr = qrcode.make(f"WIFI:T:WPA;S:{NETWORK};P:{ap};;")
    qr.save(dest / "Setup.png")
    (dest / "Setup.txt").write_text(f"""Scale Bridge    |    Private setup

1   Scan Setup.png with your phone or join {NETWORK} manually.
    Network password    {ap}

2   Choose your 2.4 GHz home network in the sign-in window.
    If it does not open, visit http://192.168.4.1 while connected.
    Return to your home Wi-Fi after saving.

3   Verify and trust the certificate before visiting https://{HOST}/
    First sign-in code    {code}
    Choose an administrator password of at least 12 characters.

Certificate SHA-256    {cert.fingerprint(hashes.SHA256()).hex()}
Keep this directory private. Only enter Garmin details on the verified dashboard.
""")
    print("Created private device inputs, Setup.txt and Setup.png.")


def sign_update(dest, image):
    data = image.read_bytes()
    if not data or data[0] != 0xE9 or len(data) > 0x600000:
        raise SystemExit(
            "Expected a valid ESP application image that fits the update slot."
        )
    signer = ser.load_pem_private_key((dest / "sign.pem").read_bytes(), None)
    signature = signer.sign(data, padding.PKCS1v15(), hashes.SHA256())
    (dest / "update.sbu").write_bytes(signature + data)
    print("Signed private update.sbu with this device's signing key.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("private_dir", type=Path)
    parser.add_argument(
        "image", type=Path, nargs="?", help="Firmware to sign instead of creating keys"
    )
    args = parser.parse_args()
    os.umask(0o077)
    dest = args.private_dir.resolve()
    if dest.is_relative_to(Path(__file__).resolve().parent):
        parser.error("Keep private inputs outside the repository.")
    if args.image:
        sign_update(dest, args.image)
    else:
        create_device(dest)


if __name__ == "__main__":
    main()
