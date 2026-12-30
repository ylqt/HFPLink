#!/usr/bin/env python3
"""CH32 USB updater. Status is read-only; only 'update IMAGE' programs Flash."""
import argparse
import pathlib
import struct
import time
import zlib
from contextlib import contextmanager

VID = 0xCAFE
APP, RECOVERY, DIRECT = 0x2030, 0x2031, 0x2032
EP_OUT, EP_IN = 0x05, 0x85


def get_backend(libusb=None):
    """Return a PyUSB libusb-1.0 backend; optionally load a specific DLL."""
    import usb.backend.libusb1
    if libusb:
        dll = str(pathlib.Path(libusb).resolve(strict=True))
        backend = usb.backend.libusb1.get_backend(find_library=lambda _: dll)
    else:
        backend = usb.backend.libusb1.get_backend()
        if backend is None:
            try:
                import libusb_package
            except ImportError:
                pass
            else:
                backend = libusb_package.get_libusb1_backend()
    if backend is None:
        raise RuntimeError('No libusb-1.0 backend: install libusb-package or supply --libusb PATH')
    return backend


def find(pid, serial=None, *, vid=VID, backend=None):
    """Find a unique matching device, or None. Never pick the first of several boards."""
    import usb.core
    devices = usb.core.find(find_all=True, idVendor=vid, idProduct=pid, backend=backend)
    matches = [d for d in devices if serial is None or d.serial_number == serial]
    if len(matches) > 1:
        raise RuntimeError(f'Multiple {vid:04x}:{pid:04x} devices; specify a unique --serial')
    return matches[0] if matches else None


def claim(d, interface=None, *, ep_out=EP_OUT, ep_in=EP_IN):
    """Claim the vendor interface with this bulk pair. Leave other functions alone."""
    import usb.util
    cfg = d.get_active_configuration()
    for itf in cfg:
        if itf.bInterfaceClass != 0xff or itf.bAlternateSetting != 0:
            continue
        if interface is not None and itf.bInterfaceNumber != interface:
            continue
        bulk = {e.bEndpointAddress for e in itf if (e.bmAttributes & 3) == 2}
        if {ep_out, ep_in} <= bulk:
            usb.util.claim_interface(d, itf.bInterfaceNumber)
            return itf.bInterfaceNumber
    raise RuntimeError(f'No vendor bulk pair {ep_out:#04x}/{ep_in:#04x} on PID {d.idProduct:04x}')


@contextmanager
def claimed(d, **kwargs):
    import usb.util
    try:
        claim(d, **kwargs)
        yield d
    finally:
        usb.util.dispose_resources(d)


def exchange(d, p, *, timeout=15000, ep_out=EP_OUT, ep_in=EP_IN, reply_len=None):
    """One updater-style opcode/status transaction. Timeout is in ms; no write retries."""
    if not 1 <= len(p) <= 32:
        raise ValueError('Command must fit one 1..32 byte USB transfer')
    if d.write(ep_out, p, timeout=timeout) != len(p):
        raise RuntimeError(f'Command {p[0]:02x}: short USB write')
    r = bytes(d.read(ep_in, 32, timeout=timeout))
    if len(r) < 2 or r[0] != p[0] or r[1] or (reply_len is not None and len(r) != reply_len):
        raise RuntimeError(f'Command {p[0]:02x}: invalid or rejected reply {r.hex()}')
    return r


def info(d):
    base, capacity, mode = struct.unpack_from('<IIB', exchange(d, b'\x01', reply_len=11), 2)
    if (d.idProduct, mode) not in ((APP, 0), (RECOVERY, 1)):
        raise RuntimeError(f'INFO mode {mode} disagrees with PID {d.idProduct:04x}')
    return base, capacity


def validate_package(packed, layout):
    if len(packed) < 16:
        raise ValueError('Truncated update header')
    base, capacity = layout
    magic, length, crc, entry = struct.unpack_from('<4I', packed)
    body = packed[16:]
    if (magic != 0x3148434E or entry != base or length != len(body) or length & 1
            or not 512 <= length <= capacity or zlib.crc32(body) != crc):
        raise ValueError('Invalid package magic, entry, length, capacity or CRC32')
    # Same WCH reset JAL and 69 vector words as this L103 Recovery's vector_ok().
    insn, *vectors = struct.unpack_from('<70I', body)
    offset = ((insn >> 21) & 1023) * 2 + ((insn >> 20) & 1) * 2048 + (insn & 0xff000)
    if ((insn & 0x80000fff) != 0x6f or not 0 < offset < length or vectors[0] != base
            or any(v and (v & 1 or not base <= v < base + length) for v in vectors[2:])):
        raise ValueError('Invalid L103 reset jump or application vectors')
    return body, crc


def program(d, packed, body):
    exchange(d, b'\x10' + packed[:16], reply_len=2)
    for off in range(0, len(body), 26):
        try:
            exchange(d, b'\x11' + struct.pack('<I', off) + body[off:off+26], reply_len=2)
        except Exception as exc:
            raise RuntimeError(f'DATA at offset {off}: {exc}') from exc
    exchange(d, b'\x12', reply_len=2)


@contextmanager
def wait_ready(pid, serial, backend, seconds=15):
    """Wait for the same board to expose a usable interface, not just a PID."""
    import usb.core
    import usb.util
    deadline = time.monotonic() + seconds
    last = None
    while time.monotonic() < deadline:
        d = None
        try:
            d = find(pid, serial, backend=backend)
            if d is not None:
                try:
                    claim(d)
                    layout = info(d)
                except Exception:
                    usb.util.dispose_resources(d)
                    raise
                break
        except (usb.core.USBError, NotImplementedError) as exc:
            # libusb_open can return NOT_SUPPORTED during Windows re-enumeration.
            last = exc
        time.sleep(0.1)
    else:
        raise RuntimeError(f'{serial}: PID {pid:04x} did not become ready (check WinUSB binding): {last or "not found"}')
    try:
        yield d, layout
    finally:
        usb.util.dispose_resources(d)


def run(a):
    backend = get_backend(a.libusb)
    matches = [d for pid in (APP, RECOVERY) if (d := find(pid, a.serial, backend=backend)) is not None]
    if len(matches) > 1:
        raise RuntimeError('Both application and recovery devices found; specify a unique --serial')
    if not matches:
        if find(DIRECT, a.serial, backend=backend) is not None:
            raise RuntimeError('PID 2032: built without bootloader, no USB update/status endpoint')
        raise RuntimeError('No matching CH32 USB device found')
    d = matches[0]
    with claimed(d):
        layout = info(d)
        print(f'USB PID={d.idProduct:04x}, mode={"application" if d.idProduct == APP else "recovery"}, '
              f'APP=0x{layout[0]:08x}, max={layout[1]}')
        if a.command == 'status':
            if d.idProduct == APP:
                state, crc, stack, drops = struct.unpack_from('<4I', exchange(d, b'\x20', reply_len=18), 2)
                print(f'target_state={state}, target_CRC32={crc:08X}, stack_unused={stack}, UART_drops={drops}')
            return
        if a.command == 'update':
            packed = a.image.read_bytes()
            body, crc = validate_package(packed, layout)
        serial = d.serial_number
        if not serial:
            raise RuntimeError('No serial number: cannot safely follow board across reset')
        if d.idProduct == APP:
            # Firmware checkpoints pending MSC writes before acknowledging ENTER_BOOT.
            exchange(d, b'\x02', reply_len=2)
    with wait_ready(RECOVERY, serial, backend) as (d, boot_layout):
        if boot_layout != layout:
            raise RuntimeError('Recovery INFO layout changed; no BEGIN sent')
        if a.command == 'recovery':
            print(f'{serial}: Recovery INFO confirmed')
            return
        if a.command == 'update':
            program(d, packed, body)
            print(f'{serial}: COMMIT acknowledged: device checked image CRC32={crc:08X} ({len(body)} bytes) and manifest')
        exchange(d, b'\x13', reply_len=2)
    with wait_ready(APP, serial, backend) as (_, app_layout):
        if app_layout != layout:
            raise RuntimeError('Application enumerated with unexpected INFO layout')
        print(f'{serial}: application re-enumerated and INFO confirmed after RESET')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('command', nargs='?', default='status', choices=['status', 'recovery', 'reboot', 'update'])
    p.add_argument('image', nargs='?', type=pathlib.Path)
    p.add_argument('--serial')
    p.add_argument('--libusb', help='path to the libusb-1.0 shared library (DLL on Windows)')
    a = p.parse_args()
    if (a.command == 'update') != (a.image is not None):
        p.error('only update takes an image: update ch32_app.upd')
    run(a)


if __name__ == '__main__':
    try:
        main()
    except Exception as e:
        raise SystemExit(str(e))
