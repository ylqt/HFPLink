#!/usr/bin/env python3
"""把 Boot + App 合成整片 factory.bin，以及供 USB 自升级用的 ch32_app.upd。

布局（与 User/project.h 一致）：
  0x08000000  Boot            8 KiB
  0x08002000  App             最多 57,088 B
  0x0800FF00  提交页          256 B
  0x0800FFF0  页内清单        16 B（magic/长度/CRC/入口）

输入：
  obj/boot.bin   —— tools/build-boot.ps1 产物
  obj/app.bin    —— 由 MRS3 构建出的 obj/CH32L103K8U6.hex 转换而来（本脚本自动转）
"""
import argparse, os, pathlib, shutil, struct, subprocess, zlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
OBJ = ROOT / 'obj'
FLASH = 65536
BOOT_BYTES = 8192
APP_BASE = 0x00002000                     # 代码窗口是 0 基址（0x08000000 只是编程别名）
APP_LIMIT = FLASH - BOOT_BYTES - 256          # 57,088
MANIFEST_ADDR = FLASH - 16
MAGIC = 0x3148434E


def objcopy():
    gcc = os.environ.get('WCH_GCC') or shutil.which('riscv-wch-elf-gcc')
    if not gcc:
        raise SystemExit('请指定 WCH_GCC 或将 MRS3 GCC 的 bin 目录加入 PATH')
    compiler = pathlib.Path(gcc)
    return compiler.with_name('riscv-wch-elf-objcopy' + compiler.suffix)


def app_image():
    bin_path = OBJ / 'app.bin'
    hex_path = OBJ / 'CH32L103K8U6.hex'
    if not hex_path.is_file():
        raise SystemExit('缺少 obj/CH32L103K8U6.hex：先在 MRS3 里 Build 或指定 --app-bin')
    subprocess.run([objcopy(), '-I', 'ihex', '-O', 'binary', hex_path, bin_path], check=True)
    return bin_path.read_bytes()


def check_app_vectors(app):
    """Mirror the L103 Boot's vector_ok before emitting an installable image."""
    if len(app) < 512:
        raise SystemExit('App too short for L103 startup')
    insn, *vectors = struct.unpack_from('<70I', app)  # reset jump + 69 entries
    offset = ((insn >> 21) & 1023) * 2 + ((insn >> 20) & 1) * 2048 + (insn & 0xff000)
    if (insn & 0x80000fff) != 0x6f or not 0 < offset < len(app):
        raise SystemExit('App reset JAL invalid')
    if vectors[0] != APP_BASE:
        raise SystemExit(f'App vector[0]={vectors[0]:#010x}, expected {APP_BASE:#010x}')
    for i, addr in enumerate(vectors[2:], 2):
        if addr and (addr & 1 or not APP_BASE <= addr < APP_BASE + len(app)):
            raise SystemExit(f'App vector[{i}] invalid: {addr:#010x}')


def main():
    p = argparse.ArgumentParser(description='合成 factory.bin / ch32_app.upd')
    p.add_argument('--boot', type=pathlib.Path, default=OBJ / 'boot.bin')
    p.add_argument('--app-bin', type=pathlib.Path, help='显式使用指定 App BIN 代替 IDE 生成的 HEX')
    p.add_argument('--out', type=pathlib.Path, default=OBJ)
    a = p.parse_args()

    boot = a.boot.read_bytes()
    app = a.app_bin.read_bytes() if a.app_bin else app_image()
    if not boot or len(boot) > BOOT_BYTES:
        raise SystemExit(f'Boot 长度异常: {len(boot)}')
    if len(app) % 2:
        raise SystemExit('App 长度必须为偶数')
    if not app or len(app) > APP_LIMIT:
        raise SystemExit(f'App 超限: {len(app)} > {APP_LIMIT}')
    check_app_vectors(app)

    crc = zlib.crc32(app) & 0xFFFFFFFF
    manifest = struct.pack('<4I', MAGIC, len(app), crc, APP_BASE)

    factory = bytearray(b'\xFF' * FLASH)
    factory[:len(boot)] = boot
    factory[BOOT_BYTES:BOOT_BYTES + len(app)] = app
    factory[MANIFEST_ADDR:] = manifest
    a.out.mkdir(parents=True, exist_ok=True)
    (a.out / 'factory.bin').write_bytes(factory)
    (a.out / 'ch32_app.upd').write_bytes(manifest + app)
    # ISP 需要 0 基址 HEX。转换出错必须终止，不能误报上次的文件为本次产物。
    subprocess.run([objcopy(), '-I', 'binary', '-O', 'ihex', a.out / 'factory.bin',
                    a.out / 'factory.hex'], check=True)

    print(f'boot    = {len(boot):6d} B / {BOOT_BYTES}')
    print(f'app     = {len(app):6d} B / {APP_LIMIT}')
    print(f'crc32   = 0x{crc:08X}')
    print(f'output  = {a.out}: factory.bin, factory.hex (0 基址), ch32_app.upd')


if __name__ == '__main__':
    main()
