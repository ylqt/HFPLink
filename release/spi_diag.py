#!/usr/bin/env python3
"""Test the programmer's external SPI NOR via EP5 (App PID 2030 only)."""
import argparse
import struct
import sys

SECTOR = 4096
ERRORS = {1: 'unsupported command, mode or address', 2: 'busy (MSC, pending target image or diagnostic session)',
          3: 'JEDEC probe failed', 4: 'original data could not be read consistently',
          5: 'pattern test failed; original sector restored',
          6: 'RESTORE FAILED: leave powered, run info and retry-restore',
          7: 'could not checkpoint acknowledged MSC writes; maintenance refused'}


def transact(dev, frame, length):
    if dev.write(0x05, frame, timeout=5000) != len(frame):
        raise RuntimeError('short USB write')
    r = bytes(dev.read(0x85, 32, timeout=30000))
    if len(r) < 2 or r[0] != frame[0]:
        raise RuntimeError('invalid EP5 response: ' + r.hex())
    if r[1]:
        raise RuntimeError(ERRORS.get(r[1], f'unknown status {r[1]}'))
    if len(r) != length:
        raise RuntimeError('unexpected EP5 response length: ' + r.hex())
    return r


def number(s):
    return int(s, 0)


def run(dev, args):
    if args.command == 'progress':
        state, phase, index, total = struct.unpack_from('<4I', transact(dev, b'\x39', 18), 2)
        phases = ('map-clear', 'map-build/CRC', 'compact', 'readback', 'commit', 'staged-copy')
        detail = phases[phase] if phase < len(phases) else str(phase)
        print(f'target_state={state} phase={detail} steps={index}/{total}')
        return
    info = transact(dev, b'\x30', 16)
    version, mode, jedec, capacity, last = struct.unpack_from('<BBIII', info, 2)
    if version != 1:
        raise RuntimeError(f'unsupported diagnostic protocol {version}')
    print(f'JEDEC={jedec:06X} bytes={capacity} mode={mode} last_sector=0x{last:08X}')
    if args.command == 'info':
        return
    if args.command == 'retry-restore':
        if mode != 3 or args.offset != last:
            raise ValueError('specify --offset matching the failed sector in info')
        transact(dev, b'\x34' + struct.pack('<I', last), 2)
        print('Original sector restored and verified.')
        return
    write = args.command == 'test'
    if not capacity:
        raise ValueError('no supported chip detected')
    if args.all and (args.offset is not None or args.length is not None):
        raise ValueError('--all cannot be combined with a range')
    if write and (not args.confirm_write or not args.all and args.length is None):
        raise ValueError('test requires --confirm-write and either --length or --all')
    start = args.offset or 0
    size = capacity - start if args.length is None else args.length
    if start < 0 or size <= 0 or (start | size) % SECTOR or start + size > capacity:
        raise ValueError('range must be 4 KiB aligned and inside the physical chip')
    opened = transact(dev, b'\x31\x02TEST' if write else b'\x31\x01', 6)
    try:
        if struct.unpack_from('<I', opened, 2)[0] != capacity:
            raise RuntimeError('chip capacity changed at probe')
        for addr in range(start, start + size, SECTOR):
            try:
                r = transact(dev, bytes([0x35 if write else 0x32]) + struct.pack('<I', addr), 10)
                actual, crc = struct.unpack_from('<II', r, 2)
                if actual != addr:
                    raise RuntimeError('sector address mismatch')
            except Exception as exc:
                raise RuntimeError(f'sector 0x{addr:08X}: {exc}') from exc
            done = addr + SECTOR - start
            if done % (256 * 1024) == 0 or done == size:
                print(f'{done}/{size} bytes; last sector CRC32={crc:08X}', flush=True)
    except BaseException:
        # Do not mask a restore failure/transport error with a second error.
        try:
            transact(dev, b'\x33', 2)
        except Exception as close_err:
            print(f'close: {close_err}', file=sys.stderr)
        raise
    transact(dev, b'\x33', 2)
    print('PASS: ' + ('pattern and restore verified' if write else 'two reads agreed') + f' for {size} bytes')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('command', nargs='?', choices=('info', 'progress', 'scan', 'test', 'retry-restore'), default='info')
    p.add_argument('--serial'); p.add_argument('--libusb', help='path to libusb-1.0 DLL')
    p.add_argument('--offset', type=number); p.add_argument('--length', type=number)
    p.add_argument('--all', action='store_true'); p.add_argument('--confirm-write', action='store_true',
                   help='temporarily erase sectors; backup required, power loss can corrupt data')
    args = p.parse_args()
    from usb_upgrade import APP, claimed, find, get_backend
    dev = find(APP, args.serial, backend=get_backend(args.libusb))
    if dev is None:
        raise RuntimeError('No matching programmer in App mode (CAFE:2030)')
    with claimed(dev, interface=4):
        run(dev, args)


if __name__ == '__main__':
    try:
        main()
    except Exception as err:
        sys.exit(str(err))
