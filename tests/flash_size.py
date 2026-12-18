#!/usr/bin/env python3
"""P4 固件标示的闪存大小：比板子实际的大，开机检查不过、一直重启。标 4MB 就能在 4／8／16MB 以上的板子跑，
所以分区也不能超出 4MB（同 S3 主树的检查）。带档名时检查编好的 full_0x0.bin；P4 的启动程式在 0x2000。"""
import pathlib, sys
ROOT = pathlib.Path(__file__).resolve().parent.parent
MB = 1 << 20
s = (ROOT / "p4-single" / "sdkconfig.defaults").read_text("utf-8")
assert "\nCONFIG_ESPTOOLPY_FLASHSIZE_4MB=y\n" in s and "FLASHSIZE_16MB=y" not in s, "p4-single 要标成 4MB"
for f in sys.argv[1:]:
    d = pathlib.Path(f).read_bytes()
    for off in (0x2000, 0x10000):
        assert d[off] == 0xE9 and d[off + 3] >> 4 == 2, f"{f} 在 {off:#x} 的映像不是标 4MB"
    end = 0
    for i in range(0x8000, 0x8C00, 32):
        if d[i:i + 2] != b"\xaa\x50": break
        end = max(end, int.from_bytes(d[i + 4:i + 8], "little") + int.from_bytes(d[i + 8:i + 12], "little"))
    assert 0 < end <= 4 * MB and len(d) <= end, f"{f} 的分区超出 4MB"
print("闪存大小标示通过")
