"""Build-time contract check for the application binary consumed by browser OTA."""
import hashlib
import json
import struct
import subprocess
from pathlib import Path

Import("env")

try:
    build_id = subprocess.check_output(
        ["git", "rev-parse", "--short=12", "HEAD"], text=True
    ).strip()
    if subprocess.check_output(["git", "status", "--porcelain"], text=True).strip():
        build_id += "+"
except (OSError, subprocess.CalledProcessError):
    build_id = "local"
env.Append(CPPDEFINES=[("BLINDS_BUILD_ID", '\\"' + build_id + '\\"')])


def check_ota(source, target, env):
    path = Path(str(target[0]))
    data = path.read_bytes()
    if (len(data) < 416 or data[0] != 0xE9 or data[12:14] != b"\x05\x00"
            or data[23] != 1 or data[32:36] != b"\x32\x54\xcd\xab"):
        raise RuntimeError("OTA requires an ESP32-C3 application image with SHA-256")
    fields = struct.unpack("<8sI16s12s24s24sII8s16s8s", data[288:416])
    if fields[0] != b"BLNDOTA1" or fields[1] != 1:
        raise RuntimeError("Blinds OTA metadata is missing at binary offset 288")
    text = lambda value: value.split(b"\0", 1)[0].decode("ascii")
    manifest = dict(zip(("product", "target", "hardware", "version"), map(text, fields[2:6])))
    manifest.update(schema=fields[1], epoch=fields[6], minimumSourceEpoch=fields[7],
                    pins=list(fields[8]), build=text(fields[9]), size=len(data),
                    sha256=hashlib.sha256(data).hexdigest())
    path.with_suffix(".ota.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"OTA metadata verified: {manifest['version']} ({manifest['build']}), {len(data)} bytes")


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", check_ota)
