#!/usr/bin/env python3
"""Build JoviWinCE's all-in-one release ZIP (Careasy APK + WinCE receiver)."""

from __future__ import annotations

import argparse
import hashlib
import re
import shutil
import struct
import zipfile
from pathlib import Path, PurePosixPath

ZIP_TIMESTAMP = (2026, 12, 23, 0, 0, 0)
CAREASY_APK_VERSION = "1.0.6"
CAREASY_APK_SHA256 = "ef9a205b32c81676e6c7d2467d25fae79a8d05c51afef89feef3617487510cca"
GSFINDER_SHA256 = "de949822f8a8c5503b013581a0d593584502b6e4e474e5387822dad12a6940f6"


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def validate_pe(data: bytes, label: str) -> None:
    if len(data) < 256 or data[:2] != b"MZ":
        raise ValueError(f"{label}: missing MZ header")
    header = struct.unpack_from("<I", data, 60)[0]
    if header + 96 > len(data) or data[header : header + 4] != b"PE\0\0":
        raise ValueError(f"{label}: invalid PE signature")
    machine = struct.unpack_from("<H", data, header + 4)[0]
    optional = header + 24
    magic = struct.unpack_from("<H", data, optional)[0]
    major, minor = struct.unpack_from("<HH", data, optional + 48)
    subsystem = struct.unpack_from("<H", data, optional + 68)[0]
    if (machine, magic, major, minor, subsystem) != (0x1C2, 0x10B, 6, 0, 9):
        raise ValueError(
            f"{label}: expected ARM/Thumb PE32 Windows CE GUI 6.0, got "
            f"machine=0x{machine:04x} magic=0x{magic:04x} "
            f"os={major}.{minor} subsystem={subsystem}"
        )


def validate_apk(data: bytes, label: str) -> None:
    expected = CAREASY_APK_SHA256
    actual = digest(data)
    if actual != expected:
        raise ValueError(f"{label}: SHA-256 mismatch: expected {expected}, got {actual}")
    try:
        import io
        with zipfile.ZipFile(io.BytesIO(data)) as apk:
            names = set(apk.namelist())
            if "AndroidManifest.xml" not in names or "classes.dex" not in names:
                raise ValueError("not an Android APK")
            if apk.testzip() is not None:
                raise ValueError("APK CRC check failed")
    except zipfile.BadZipFile as error:
        raise ValueError(f"{label}: invalid APK ZIP: {error}") from error


def validate_gsfinder(data: bytes, label: str) -> None:
    if digest(data) != GSFINDER_SHA256:
        raise ValueError(f"{label}: unexpected GSFinder.exe SHA-256")
    if len(data) < 256 or data[:2] != b"MZ":
        raise ValueError(f"{label}: missing MZ header")
    header = struct.unpack_from("<I", data, 60)[0]
    if header + 96 > len(data) or data[header : header + 4] != b"PE\0\0":
        raise ValueError(f"{label}: invalid PE signature")
    machine = struct.unpack_from("<H", data, header + 4)[0]
    optional = header + 24
    magic = struct.unpack_from("<H", data, optional)[0]
    major = struct.unpack_from("<H", data, optional + 48)[0]
    subsystem = struct.unpack_from("<H", data, optional + 68)[0]
    if (machine, magic, subsystem) != (0x1C2, 0x10B, 9) or major < 5:
        raise ValueError(f"{label}: expected ARM/Thumb Windows CE GUI executable")


def manifest(files: dict[str, bytes]) -> bytes:
    return "".join(f"{digest(files[name])}  {name}\n" for name in sorted(files)).encode("utf-8")


def load_wince_zip(path: Path, version: str) -> dict[str, bytes]:
    if not path.is_file():
        raise FileNotFoundError(f"Missing WinCE release ZIP: {path}")
    prefix = "JoviWinCE/"
    files: dict[str, bytes] = {}
    with zipfile.ZipFile(path) as archive:
        if archive.testzip() is not None:
            raise ValueError("WinCE release ZIP CRC validation failed")
        names = archive.namelist()
        if f"{prefix}JoviWinCE.exe" not in names:
            raise ValueError("WinCE release ZIP is missing JoviWinCE/JoviWinCE.exe")
        for name in names:
            if not name.startswith(prefix) or name.endswith("/"):
                continue
            relative = PurePosixPath(name[len(prefix) :])
            if relative.is_absolute() or ".." in relative.parts:
                raise ValueError(f"Unsafe path in WinCE archive: {name}")
            files[relative.as_posix()] = archive.read(name)
    validate_pe(files["JoviWinCE.exe"], "JoviWinCE.exe")
    return files


def build_bundle(
    root: Path,
    output: Path,
    version: str,
    apk: Path,
    apk_version: str,
    wince_zip: Path,
) -> Path:
    apk_data = apk.read_bytes()
    validate_apk(apk_data, apk.name)
    wince_files = load_wince_zip(wince_zip, version)
    gsfinder = (root / "vendor/gsfinder/GSFinder.exe").read_bytes()
    validate_gsfinder(gsfinder, "GSFinder.exe")
    gsfinder_notice = (root / "vendor/gsfinder/NOTICE.txt").read_bytes()

    bundle_name = f"JoviWinCE-{version}"
    files: dict[str, bytes] = {}
    files[f"{bundle_name}/Careasy-{apk_version}.apk"] = apk_data
    for name, payload in wince_files.items():
        files[f"{bundle_name}/JoviWinCE/{name}"] = payload
    files[f"{bundle_name}/JoviWinCE/GSFinder.exe"] = gsfinder
    files[f"{bundle_name}/JoviWinCE/licenses/GSFinder-NOTICE.txt"] = gsfinder_notice
    files[f"{bundle_name}/licenses/GSFinder-NOTICE.txt"] = gsfinder_notice
    files[f"{bundle_name}/使用说明.txt"] = (root / "docs/快速开始.txt").read_bytes()
    files[f"{bundle_name}/README.md"] = (root / "README.md").read_bytes()
    files[f"{bundle_name}/CHANGELOG.md"] = (root / "CHANGELOG.md").read_bytes()
    files[f"{bundle_name}/LICENSE"] = (root / "LICENSE").read_bytes()
    files[f"{bundle_name}/THIRD_PARTY.md"] = (root / "THIRD_PARTY.md").read_bytes()
    files[f"{bundle_name}/docs/使用说明.md"] = (root / "docs/使用说明.md").read_bytes()
    files[f"{bundle_name}/docs/架构与原理.md"] = (root / "docs/架构与原理.md").read_bytes()
    files[f"{bundle_name}/docs/构建说明.md"] = (root / "docs/构建说明.md").read_bytes()
    files[f"{bundle_name}/docs/验证范围.md"] = (root / "docs/验证范围.md").read_bytes()
    files[f"{bundle_name}/licenses/ZCarlink-MIT.txt"] = (
        root / "vendor/zcarlink/LICENSE"
    ).read_bytes()
    files[f"{bundle_name}/licenses/Careasy-GPL-3.0-or-later.txt"] = (
        root / "licenses/Careasy-GPL-3.0-or-later.txt"
    ).read_bytes()
    files[f"{bundle_name}/licenses/Careasy-THIRD_PARTY_NOTICES.md"] = (
        root / "licenses/Careasy-THIRD_PARTY_NOTICES.md"
    ).read_bytes()
    files[f"{bundle_name}/licenses/Careasy-ZCARLINK-MIT.txt"] = (
        root / "licenses/Careasy-ZCARLINK-MIT.txt"
    ).read_bytes()
    files[f"{bundle_name}/licenses/Compiler-RT.txt"] = (
        root / "vendor/compiler-rt/LICENSE.TXT"
    ).read_bytes()
    files[f"{bundle_name}/licenses/Compiler-RT-CREDITS.txt"] = (
        root / "vendor/compiler-rt/CREDITS.TXT"
    ).read_bytes()
    files[f"{bundle_name}/SHA256SUMS.txt"] = manifest(
        {name[len(bundle_name) + 1 :]: payload for name, payload in files.items()}
    )

    output.mkdir(parents=True, exist_ok=True)
    bundle = output / f"JoviWinCE-{version}-All-In-One.zip"
    with zipfile.ZipFile(bundle, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name in sorted(files):
            info = zipfile.ZipInfo(name, date_time=ZIP_TIMESTAMP)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, files[name])

    with zipfile.ZipFile(bundle) as checked:
        if checked.testzip() is not None:
            raise ValueError("All-in-one archive CRC validation failed")
        for name, payload in files.items():
            if checked.read(name) != payload:
                raise ValueError(f"All-in-one readback mismatch: {name}")
    return bundle


def stage_release_assets(
    output: Path,
    bundle: Path,
    apk: Path,
    wince_zip: Path,
) -> None:
    assets = {
        bundle.name: bundle.read_bytes(),
        wince_zip.name: wince_zip.read_bytes(),
        apk.name: apk.read_bytes(),
    }
    for name, payload in assets.items():
        (output / name).write_bytes(payload)
    checksums = "".join(
        f"{digest(assets[name])}  {name}\n" for name in sorted(assets)
    )
    (output / "SHA256SUMS.txt").write_text(checksums, encoding="utf-8")


def main() -> None:
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default="0.7.4")
    parser.add_argument("--apk-version", default=CAREASY_APK_VERSION)
    parser.add_argument(
        "--apk",
        type=Path,
        default=root / f"dist/Careasy-{CAREASY_APK_VERSION}.apk",
    )
    parser.add_argument(
        "--wince-zip",
        type=Path,
        default=root / "dist/JoviWinCE-0.7.4-wince-arm.zip",
    )
    parser.add_argument("--output", type=Path, default=root / "release")
    arguments = parser.parse_args()
    if not re.fullmatch(r"[0-9]+\.[0-9]+(?:\.[0-9]+)?(?:-[A-Za-z0-9.]+)?", arguments.version):
        parser.error("Version must be numeric with an optional suffix")
    if not re.fullmatch(r"\d+\.\d+\.\d+", arguments.apk_version):
        parser.error("APK version must be numeric <major>.<minor>.<patch>")

    output = arguments.output.resolve()
    if output.exists():
        shutil.rmtree(output)
    apk = arguments.apk.resolve()
    wince_zip = arguments.wince_zip.resolve()
    bundle = build_bundle(root, output, arguments.version, apk, arguments.apk_version, wince_zip)
    stage_release_assets(output, bundle, apk, wince_zip)
    print(f"Created {bundle} ({bundle.stat().st_size} bytes)")
    print((output / "SHA256SUMS.txt").read_text(encoding="utf-8"), end="")


if __name__ == "__main__":
    main()
