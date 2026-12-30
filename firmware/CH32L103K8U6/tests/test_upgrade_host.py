"""Offline PyUSB simulation. No USB modules or attached board required."""
import contextlib
import io
import pathlib
import struct
import sys
import unittest
import zlib
from types import SimpleNamespace as NS
from unittest.mock import Mock, patch

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'tools'))
import usb_upgrade as u


class Interface(list):
    bInterfaceClass = 255
    bAlternateSetting = 0

    def __init__(self, index, ep):
        super().__init__(NS(bEndpointAddress=e, bmAttributes=2) for e in (ep, ep | 128))
        self.bInterfaceNumber = index


class Board:
    serial_number = 'TEST123'

    def __init__(self, pid, bus):
        self.idProduct, self.bus = pid, bus
        self.log = []
        self.state = 0
        self.capacity = 57088

    def get_active_configuration(self):
        if self.idProduct == u.APP:
            return [Interface(3, 4), Interface(4, 5)]
        return [Interface(0, 5)]

    def write(self, ep, data, timeout):
        assert ep == 5 and timeout > 0
        self.log.append(data)
        return len(data)

    def read(self, ep, length, timeout):
        assert ep == 133 and length == 32
        op = self.log[-1][0]
        payload = b''
        if op == 1:
            payload = struct.pack('<IIB', 8192, self.capacity, self.idProduct == u.RECOVERY)
        elif op == 32:
            payload = struct.pack('<4I', self.state, 0, 0, 0)
        elif op in (2, 19):
            self.bus.pid = u.RECOVERY if op == 2 else u.APP
        return bytes([op, 0]) + payload


class Upgrade(unittest.TestCase):
    def setUp(self):
        self.bus = NS(pid=u.APP)
        self.app, self.boot = [Board(pid, self.bus) for pid in (u.APP, u.RECOVERY)]
        self.devices = {u.APP: self.app, u.RECOVERY: self.boot}
        core = NS(find=Mock(side_effect=lambda **k: [self.devices[k['idProduct']]]
                       if k['idProduct'] == self.bus.pid else []), USBError=OSError)
        self.usb = NS(core=core, util=NS(claim_interface=Mock(), dispose_resources=Mock()))
        self.enter(patch.dict(sys.modules, {'usb': self.usb, 'usb.core': core, 'usb.util': self.usb.util}))
        self.enter(patch.object(u, 'get_backend', return_value=object()))
        self.args = NS(command='update', image=Mock(), libusb=None, serial=self.app.serial_number)
        self.body = struct.pack('<II', 0x1400006f, 8192) + bytes(506)
        self.args.image.read_bytes.return_value = self.package(self.body)
        self.output = self.enter(contextlib.redirect_stdout(io.StringIO()))

    def enter(self, cm):
        result = cm.__enter__()
        self.addCleanup(cm.__exit__, None, None, None)
        return result

    def package(self, body):
        return struct.pack('<4I', 0x3148434e, len(body), zlib.crc32(body), 8192) + body

    def test_roundtrip(self):
        u.run(self.args)
        self.assertEqual(self.app.log, [b'\x01', b'\x02', b'\x01'])
        data = [p for p in self.boot.log if p[0] == 17]
        self.assertEqual([struct.unpack_from('<I', p, 1)[0] for p in data], list(range(0, 514, 26)))
        self.assertEqual(b''.join(p[5:] for p in data), self.body)
        self.assertEqual(self.boot.log[-2:], [b'\x12', b'\x13'])
        self.assertIn('INFO confirmed', self.output.getvalue())
        self.assertEqual([c.args[1] for c in self.usb.util.claim_interface.call_args_list], [4, 0, 4])

    def test_recovery_only(self):
        self.args.command = 'recovery'
        u.run(self.args)
        self.assertEqual(self.app.log, [b'\x01', b'\x02'])
        self.assertEqual(self.boot.log, [b'\x01'])

    def test_reboot_to_app(self):
        self.args.command = 'reboot'
        u.run(self.args)
        self.assertEqual(self.boot.log, [b'\x01', b'\x13'])
        self.assertEqual(self.app.log, [b'\x01', b'\x02', b'\x01'])

    def test_readonly(self):
        self.args.command = 'status'
        u.run(self.args)
        self.assertEqual(self.app.log, [b'\x01', b'\x20'])

    def test_recheck_layout(self):
        self.boot.capacity -= 256
        with self.assertRaisesRegex(RuntimeError, 'layout changed'):
            u.run(self.args)
        self.assertEqual(self.boot.log, [b'\x01'])

    def test_bad_images(self):
        for body in (b'', self.body[:511], self.body[:-1], bytes(514), self.body[:4] + bytes(510)):
            with self.assertRaises(ValueError):
                u.validate_package(self.package(body), (8192, 57088))
        self.args.image.read_bytes.return_value += b'x'
        with self.assertRaises(ValueError):
            u.run(self.args)
        self.assertEqual(self.app.log, [b'\x01'])

    def test_maintenance_granted_by_busy_device(self):
        self.app.state = 2
        u.run(self.args)
        self.assertIn(b'\x02', self.app.log)
        self.assertIn('COMMIT acknowledged', self.output.getvalue())

    def test_ambiguous_and_wrong_serial(self):
        self.assertIsNone(u.find(u.APP, 'OTHER'))
        self.usb.core.find.side_effect = lambda **kw: [self.app, self.app]
        with self.assertRaisesRegex(RuntimeError, 'Multiple'):
            u.find(u.APP)

    def test_invalid_reply(self):
        for reply in (b'', b'\x02\x00', b'\x01\x01', b'\x01\x00'):
            self.app.read = Mock(return_value=reply)
            with self.assertRaises(RuntimeError):
                u.info(self.app)
        self.app.write = Mock(return_value=0)
        with self.assertRaisesRegex(RuntimeError, 'short USB write'):
            u.info(self.app)

    def test_reset_without_app(self):
        self.enter(patch.object(u.time, 'monotonic', side_effect=range(0, 100, 5)))
        self.enter(patch.object(u.time, 'sleep'))
        read = self.boot.read
        def no_reboot(*args, **kw):
            r = read(*args, **kw)
            self.bus.pid = u.RECOVERY
            return r
        self.boot.read = no_reboot
        with self.assertRaisesRegex(RuntimeError, '2030 did not become ready'):
            u.run(self.args)
        self.assertIn('COMMIT acknowledged', self.output.getvalue())
        self.assertNotIn('INFO confirmed', self.output.getvalue())


if __name__ == '__main__':
    unittest.main()
