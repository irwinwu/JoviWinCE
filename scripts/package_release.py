import argparse
import hashlib
from pathlib import Path
import re
import struct
import zipfile

GSFINDER_SHA256 = 'de949822f8a8c5503b013581a0d593584502b6e4e474e5387822dad12a6940f6'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def validate_executable(data):
    if len(data) < 256 or data[:2] != b'MZ':
        raise ValueError('Expected a Windows CE PE executable')
    header = struct.unpack_from('<I', data, 60)[0]
    if header + 96 > len(data) or data[header:header + 4] != b'PE\0\0':
        raise ValueError('Invalid PE header')
    machine = struct.unpack_from('<H', data, header + 4)[0]
    optional = header + 24
    magic = struct.unpack_from('<H', data, optional)[0]
    major, minor = struct.unpack_from('<HH', data, optional + 48)
    subsystem = struct.unpack_from('<H', data, optional + 68)[0]
    if (machine, magic, major, minor, subsystem) != (0x1C2, 0x10B, 6, 0, 9):
        raise ValueError('Expected ARM/Thumb PE32, Windows CE GUI 6.0')


def validate_gsfinder(data):
    if digest(data) != GSFINDER_SHA256:
        raise ValueError('Unexpected GSFinder.exe SHA-256')
    if len(data) < 256 or data[:2] != b'MZ':
        raise ValueError('Expected a Windows CE PE executable for GSFinder.exe')
    header = struct.unpack_from('<I', data, 60)[0]
    if header + 96 > len(data) or data[header:header + 4] != b'PE\0\0':
        raise ValueError('Invalid PE header for GSFinder.exe')
    machine = struct.unpack_from('<H', data, header + 4)[0]
    optional = header + 24
    magic = struct.unpack_from('<H', data, optional)[0]
    major = struct.unpack_from('<H', data, optional + 48)[0]
    subsystem = struct.unpack_from('<H', data, optional + 68)[0]
    if (machine, magic, subsystem) != (0x1C2, 0x10B, 9) or major < 5:
        raise ValueError('Expected ARM/Thumb Windows CE GUI GSFinder.exe')


def package(version, executable, output_directory):
    root = Path(__file__).resolve().parents[1]
    data = executable.resolve().read_bytes()
    validate_executable(data)
    gsfinder = (root / 'vendor/gsfinder/GSFinder.exe').read_bytes()
    validate_gsfinder(gsfinder)
    files = {
        'JoviWinCE.exe': data,
        'GSFinder.exe': gsfinder,
        'docs/使用说明.md': (root / 'docs/使用说明.md').read_bytes(),
        'docs/架构与原理.md': (root / 'docs/架构与原理.md').read_bytes(),
        'docs/构建说明.md': (root / 'docs/构建说明.md').read_bytes(),
        'docs/验证范围.md': (root / 'docs/验证范围.md').read_bytes(),
        'README.md': (root / 'README.md').read_bytes(),
        'CHANGELOG.md': (root / 'CHANGELOG.md').read_bytes(),
        'LICENSE': (root / 'LICENSE').read_bytes(),
        'THIRD_PARTY.md': (root / 'THIRD_PARTY.md').read_bytes(),
        'image-edge.txt': b'auto\n',
        'licenses/ZCarlink-MIT.txt': (root / 'vendor/zcarlink/LICENSE').read_bytes(),
        'licenses/Compiler-RT.txt': (root / 'vendor/compiler-rt/LICENSE.TXT').read_bytes(),
        'licenses/Compiler-RT-CREDITS.txt': (root / 'vendor/compiler-rt/CREDITS.TXT').read_bytes(),
        'licenses/GSFinder-NOTICE.txt': (root / 'vendor/gsfinder/NOTICE.txt').read_bytes(),
    }
    manifest = ''.join(f'{digest(content)}  {name}\n' for name, content in sorted(files.items()))
    files['SHA256SUMS.txt'] = manifest.encode('utf-8')
    output_directory.mkdir(parents=True, exist_ok=True)
    archive = output_directory / f'JoviWinCE-{version}-wince-arm.zip'
    with zipfile.ZipFile(archive, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=9) as output:
        for name, content in sorted(files.items()):
            info = zipfile.ZipInfo('JoviWinCE/' + name, date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            output.writestr(info, content)
    with zipfile.ZipFile(archive) as checked:
        if checked.testzip() is not None:
            raise ValueError('Archive CRC validation failed')
        for name, content in files.items():
            if checked.read('JoviWinCE/' + name) != content:
                raise ValueError('Archive readback mismatch: ' + name)
    checksum = f'{digest(archive.read_bytes())}  {archive.name}\n'
    (output_directory / 'SHA256SUMS.txt').write_text(checksum, encoding='utf-8')
    print(f'Created {archive} ({archive.stat().st_size} bytes)')
    print(checksum.strip())


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description='Package the allowlisted WinCE receiver files')
    parser.add_argument('--version', default='0.7.4')
    parser.add_argument('--exe', type=Path, default=root / 'build/JoviWinCE.exe')
    parser.add_argument('--output', type=Path, default=root / 'dist')
    arguments = parser.parse_args()
    if not re.fullmatch(r'[0-9]+\.[0-9]+(?:\.[0-9]+)?(?:-[A-Za-z0-9.]+)?', arguments.version):
        parser.error('Version must be numeric with an optional suffix')
    package(arguments.version, arguments.exe, arguments.output.resolve())


if __name__ == '__main__':
    main()
