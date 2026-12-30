#!/usr/bin/env python3
"""Offline integrity checks for the K8U6 bundle, optionally against a clean rebuild."""
import argparse
import hashlib
from pathlib import Path
import struct
import zlib

from make_factory import APP_BASE, APP_LIMIT, FLASH, MAGIC, check_app_vectors

RELEASE = Path(__file__).resolve().parents[3] / 'release'
HEX, UPD = 'HFPLink_K8U6_factory.hex', 'HFPLink_K8U6.upd'


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def decode_hex(data):
    # The WCH release is a dense, zero-based 64 KiB image with no extended addresses.
    lines = data.splitlines()
    require(lines and lines[-1] == b':00000001FF', 'Missing Intel HEX EOF')
    flash = bytearray()
    for number, line in enumerate(lines[:-1], 1):
        record = bytes.fromhex(line[1:].decode('ascii'))
        require(line.startswith(b':') and len(record) >= 6 and record[0] + 5 == len(record)
                and record[3] == 0 and sum(record) % 256 == 0
                and int.from_bytes(record[1:3], 'big') == len(flash), f'Bad HEX record {number}')
        flash.extend(record[4:-1])
    require(len(flash) == FLASH, 'Expected exactly 65536 bytes at 0x0000')
    return flash


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, help='diagnostic output directory to compare')
    args = parser.parse_args()
    listed = set()
    for line in (RELEASE / 'SHA256SUMS.txt').read_text(encoding='utf-8').splitlines():
        digest, name = line.split('  ', 1)
        require(Path(name).name == name and name not in listed, 'Invalid checksum list')
        require(hashlib.sha256((RELEASE / name).read_bytes()).hexdigest() == digest, f'SHA256: {name}')
        listed.add(name)
    require(listed == {HEX, UPD, 'spi_diag.py', 'usb_upgrade.py', 'SKILL.md', 'USB升级说明.md',
                       '烧录器功能介绍.md'}, 'Incomplete checksum list')
    for tool in ('spi_diag.py', 'usb_upgrade.py'):
        require((RELEASE / tool).read_bytes() == Path(__file__).with_name(tool).read_bytes(),
                f'Tool differs from source: {tool}')
    image = (RELEASE / HEX).read_bytes()
    flash = decode_hex(image)
    package = (RELEASE / UPD).read_bytes()
    manifest, app = package[:16], package[16:]
    require(manifest == flash[-16:] and len(manifest) == 16, 'Manifest mismatch')
    require(512 <= len(app) <= APP_LIMIT and not len(app) % 2, 'Bad App size')
    crc = zlib.crc32(app)
    require(struct.unpack('<4I', manifest) == (MAGIC, len(app), crc, APP_BASE), 'Bad package')
    check_app_vectors(app)
    end = APP_BASE + len(app)
    require(flash[APP_BASE:end] == app and flash[end:-16] == b'\xff' * (FLASH - 16 - end),
            'App or erased padding mismatch')
    require(flash[:4] != b'\xff' * 4, 'Missing Boot')
    print(f'OK: {len(listed)} SHA-256, 64 KiB HEX, UPD, App {len(app)} bytes CRC32={crc:08X}')
    if args.build:
        for name, expected in (('factory.hex', image), ('ch32_app.upd', package), ('factory.bin', flash)):
            require((args.build / name).read_bytes() == expected, f'Rebuild differs: {name}')
        print('OK: rebuilt Boot + App and packages match the release byte for byte')


if __name__ == '__main__':
    main()
