# SPDX-License-Identifier: GPL-3.0-only
"""Close the Arduino SD driver with the card deselected and ready for standby."""
Import("env")
from pathlib import Path
import hashlib


def standby(env, node):
    src = Path(node.srcnode().get_abspath())
    raw = src.read_bytes()
    if hashlib.sha256(raw).hexdigest() != "aaaade8f55c0c33ab702d08eb1cc8a9bdbaab000eda95f2cfaef041f082c465b":
        raise RuntimeError("Review Arduino SD driver teardown for this version")
    old = b"    sdTransaction(pdrv, GO_IDLE_STATE, 0, NULL);\n    ff_diskio_register(pdrv, NULL);"
    new = b"    sdDeselectCard(pdrv);\n    ff_diskio_register(pdrv, NULL);"
    if raw.count(old) != 1:
        raise RuntimeError("Expected one CMD0 in sdcard_uninit")
    # Keep every open-time reset, flush and drive cleanup. Leave the shared framework intact.
    dest = Path(env.subst("$BUILD_DIR")) / "badge_sd_standby.cpp"
    dest.parent.mkdir(parents=True, exist_ok=True)
    data = raw.replace(old, new)
    if not dest.exists() or dest.read_bytes() != data:
        dest.write_bytes(data)
    print("H752 SD standby: keep the closed card in transfer state")
    return env.File(str(dest))


env.AddBuildMiddleware(standby, "*/SD/src/sd_diskio.cpp")
