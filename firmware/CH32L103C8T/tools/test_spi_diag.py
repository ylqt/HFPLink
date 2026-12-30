import io, struct, unittest
from contextlib import redirect_stdout
from types import SimpleNamespace
from spi_diag import run


class MockUSB:
    def __init__(self, fail=0):
        self.sent = []; self.fail = fail

    def write(self, ep, data, timeout):
        assert ep == 5
        self.sent.append(data)
        return len(data)

    def read(self, ep, size, timeout):
        assert ep == 0x85 and size == 32
        p = self.sent[-1]; op = p[0]
        if op == 0x30: return struct.pack('<BBBBIII', op, 0, 1, 0, 0xef4019, 32 << 20, 0)
        if op == 0x31: return struct.pack('<BBI', op, 0, 32 << 20)
        if op in (0x32, 0x35): return bytes([op,self.fail]) + p[1:] + bytes(4)
        if op == 0x39: return struct.pack('<BB4I', op, 0, 2, 1, 128, 31743)
        return bytes([op, 0])


class Diagnostics(unittest.TestCase):
    def call(self, dev, cmd, **kw):
        opts = dict(command=cmd, offset=None, length=None, all=False, confirm_write=False); opts.update(kw)
        with redirect_stdout(io.StringIO()): run(dev, SimpleNamespace(**opts))

    def test_info_only(self):
        d=MockUSB(); self.call(d,'info'); self.assertEqual(d.sent,[b'\x30'])

    def test_progress_is_read_only(self):
        d = MockUSB()
        out = io.StringIO()
        with redirect_stdout(out):
            run(d, SimpleNamespace(command='progress'))
        self.assertEqual(d.sent, [b'\x39'])
        self.assertEqual(out.getvalue().strip(), 'target_state=2 phase=map-build/CRC steps=128/31743')

    def test_write_guard(self):
        for kw in (dict(all=True), dict(confirm_write=True), dict(length=7,confirm_write=True), dict(offset=32<<20,length=4096,confirm_write=True)):
            d=MockUSB()
            with self.assertRaises(ValueError): self.call(d, 'test', **kw)
            self.assertEqual(d.sent,[b'\x30'])

    def test_addresses_and_modes(self):
        for cmd, mode, step in [('scan',b'\x01',0x32),('test',b'\x02TEST',0x35)]:
            d=MockUSB(); self.call(d,cmd,offset=0xfff000,length=8192,confirm_write=(cmd=='test'))
            self.assertEqual(d.sent,[b'\x30',b'\x31'+mode,struct.pack('<BI',step,0xfff000),struct.pack('<BI',step,0x1000000),b'\x33'])

    def test_restore_failure_stops(self):
        d=MockUSB(6)
        with self.assertRaisesRegex(RuntimeError,'0x00000000: RESTORE FAILED'):
            self.call(d,'test',all=True,confirm_write=True)
        self.assertEqual([p[0] for p in d.sent],[0x30,0x31,0x35,0x33])


if __name__ == '__main__': unittest.main()
