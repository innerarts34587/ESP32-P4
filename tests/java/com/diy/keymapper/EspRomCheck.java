package com.diy.keymapper;

import java.io.ByteArrayOutputStream;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * 不用板子，拿假的 ROM 下载模式跑 APP 的烧录核心：P4 全量、更新、同版本不写、晶片版本不符，S3 照旧。
 * 标准答案（GOLD）是 2026-12-16 用官方 esptool 的 targets/esp32p4.py 实际跑 disable_watchdogs、power_on_flash、watchdog_reset 记下来的。
 * 参数可以给真的 P4 固件：bootloader.bin partition-table.bin p4_single.bin
 */
public class EspRomCheck {
    static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    static final String WDT_OFF = "50116018=50d83aa1 50116000=0 50116018=0 50116020=50d83aa1 5011601c=41234 50116020=0 ";
    static final String POWER = "5011010c=1 501151bc=1a345678 501151b8=7f8000ff 501153fc=20240003 501151bc=12345678 501151b8=ff 501151b8=ff 501151b8=7f ";
    static final String RESET = "50116018=50d83aa1 50116004=7d0 50116000=d0000102 50116018=0 ";

    /** 假的 ROM：收 SLIP 命令，暂存器和 flash 都在记忆体里。 */
    static final class Rom implements EspRom.Port {
        final int chip;
        final byte[] flash = new byte[4 << 20];
        final Map<Integer, Integer> regs = new HashMap<>();
        final StringBuilder log = new StringBuilder();
        boolean powered, attached;
        int written;
        private byte[] out = new byte[0];
        private final ByteArrayOutputStream z = new ByteArrayOutputStream();
        private int at, size, blocks, next;

        Rom(int chip) { this.chip = chip; Arrays.fill(flash, (byte) 0x5A); powered = chip != EspRom.CHIP_P4; }

        static int rd(byte[] b, int i) { return b[i] & 255 | (b[i + 1] & 255) << 8 | (b[i + 2] & 255) << 16 | (b[i + 3] & 255) << 24; }

        @Override public void write(byte[] b) {
            ByteArrayOutputStream f = new ByteArrayOutputStream();
            check(b[0] == (byte) 0xC0 && b[b.length - 1] == (byte) 0xC0, "SLIP 头尾");
            for (int i = 1; i < b.length - 1; i++) f.write(b[i] == (byte) 0xDB ? (b[++i] == (byte) 0xDC ? 0xC0 : 0xDB) : b[i]);
            byte[] p = f.toByteArray(), d = Arrays.copyOfRange(p, 8, p.length);
            check((p[2] & 255 | (p[3] & 255) << 8) == d.length, "长度");
            int op = p[1] & 255, val = 0, err = 0;
            byte[] data = {};
            switch (op) {
                case 0x08: break;
                case 0x14: data = new byte[20]; data[12] = (byte) chip; break;
                case 0x0A: val = regs.getOrDefault(rd(d, 0), 0); break;
                case 0x09: {
                    int a = rd(d, 0), m = rd(d, 8), v = regs.getOrDefault(a, 0) & ~m | rd(d, 4) & m;
                    regs.put(a, v);
                    log.append(String.format(m == -1 ? "%x=%x " : "%x=%x/%x ", a, rd(d, 4), m));
                    if (a == 0x501153FC) powered = true;                       // PMU_DATE：电源打开（或 ROM 已经开好）
                    break;
                }
                case 0x0D: check(powered, "flash 还没上电就连接"); attached = true; break;
                case 0x0B: check(attached, "顺序"); break;
                case 0x10:
                    size = rd(d, 0); blocks = rd(d, 4); at = rd(d, 12); next = 0; z.reset();
                    check(at % 4096 == 0 && rd(d, 8) == EspRom.BLOCK && d.length == 20, "擦除参数");
                    Arrays.fill(flash, at, at + (size + 4095) / 4096 * 4096, (byte) 0xFF);
                    break;
                case 0x11: {
                    check(rd(d, 4) == next++ && rd(d, 0) == d.length - 16, "区块顺序");
                    int c = 0xEF; for (int i = 16; i < d.length; i++) c ^= d[i] & 255;
                    check(c == rd(p, 4), "校验和");
                    z.write(d, 16, d.length - 16);
                    if (next == blocks) try {
                        java.util.zip.Inflater f2 = new java.util.zip.Inflater(); f2.setInput(z.toByteArray());
                        int n = f2.inflate(flash, at, flash.length - at); check(f2.finished() && n <= size, "解压"); written += n;
                    } catch (java.util.zip.DataFormatException e) { throw new AssertionError(e); }
                    break;
                }
                case 0x13: check(attached, "顺序"); data = EspRom.md5(flash, rd(d, 0), rd(d, 4)).getBytes(); break;
                default: err = 5;
            }
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] r = new byte[8 + data.length + 4];
            r[0] = 1; r[1] = (byte) op; r[2] = (byte) (data.length + 4);
            for (int i = 0; i < 4; i++) r[4 + i] = (byte) (val >> 8 * i);
            System.arraycopy(data, 0, r, 8, data.length);
            r[8 + data.length] = (byte) (err == 0 ? 0 : 1); r[9 + data.length] = (byte) err;
            for (int k = 0; k < (op == 8 ? 8 : 1); k++) {
                o.write(0xC0);
                for (byte x : r) if (x == (byte) 0xC0) { o.write(0xDB); o.write(0xDC); } else if (x == (byte) 0xDB) { o.write(0xDB); o.write(0xDD); } else o.write(x);
                o.write(0xC0);
            }
            out = o.toByteArray();
        }
        @Override public int read(byte[] b, int ms) {
            int n = Math.min(b.length, out.length);
            System.arraycopy(out, 0, b, 0, n);
            out = Arrays.copyOfRange(out, n, out.length);
            return n;
        }
        @Override public void lines(boolean a, boolean b) { throw new AssertionError("原生 USB 不能动 DTR／RTS"); }
    }

    static Rom p4(int major, int minor, boolean xpd) {
        Rom r = new Rom(EspRom.CHIP_P4);
        r.regs.put(0x501151BC, 0x12345678); r.regs.put(0x501151B8, 0x7F8000FF | 5 << 24); r.regs.put(0x501153FC, 0x20240000); r.regs.put(0x5011601C, 0x1234);
        r.regs.put(0x5012D04C, (major >> 2 & 1) << 23 | (major & 3) << 4 | minor);
        r.regs.put(0x5012D034, xpd ? 1 << 16 : 0);
        r.regs.put(0x5012D044, 0x22334455); r.regs.put(0x5012D048, 0x0011);
        r.regs.put(0x50110008, 4);                                              // 强制下载
        return r;
    }

    /** 和 Flash.run 同样的顺序。 */
    static EspRom.Plan flash(Rom r, byte[] img, int chip, int mode) throws Exception {
        EspRom rom = new EspRom(r);
        check(rom.sync(5) && rom.chipId() == chip, "晶片型号");
        rom.chip(chip);
        if (chip == EspRom.CHIP_P4) check(rom.mac().equals("001122334455"), "MAC " + rom.mac());
        rom.disableWatchdogs();
        if (chip == EspRom.CHIP_P4) { int v = rom.p4Revision(); check(EspRom.p4Problem(img, v) == null, "晶片版本 " + v); rom.p4PowerFlash(v); }
        rom.attachFlash(16 << 20);
        EspRom.Plan p = rom.plan(img, 0, mode);
        for (EspRom.Region g : p.regions) { rom.write(g, 0, 1, (s, d, t) -> { }); rom.verify(g); }
        rom.watchdogReset();
        return p;
    }

    static void u16(byte[] b, int at, int v) { b[at] = (byte) v; b[at + 1] = (byte) (v >> 8); }
    static void u32(byte[] b, int at, int v) { u16(b, at, v); u16(b, at + 2, v >> 16); }

    /** 假固件：分区表和 touch-side/partitions.csv 一样（NVS 0x9000、phy_init 0xF000、程式 0x10000）。 */
    static byte[] fake(int boot, int chip, String project, int seed) {
        byte[] img = new byte[0x10000 + 0x31234];
        Arrays.fill(img, 0, 0x10000, (byte) 0xFF);
        java.util.Random rnd = new java.util.Random(seed);
        byte[] app = new byte[0x31234]; rnd.nextBytes(app); System.arraycopy(app, 0, img, 0x10000, app.length);
        byte[] bl = new byte[0x5000]; new java.util.Random(1).nextBytes(bl); System.arraycopy(bl, 0, img, boot, bl.length);
        for (int at : new int[]{boot, 0x10000}) { img[at] = (byte) 0xE9; img[at + 12] = (byte) chip; img[at + 13] = 0; u16(img, at + 15, 301); u16(img, at + 17, 399); }
        int[][] parts = {{1, 2, 0x9000, 0x6000}, {1, 1, 0xF000, 0x1000}, {0, 0, 0x10000, 0x300000}};
        for (int i = 0; i < 3; i++) { int at = 0x8000 + 32 * i; img[at] = (byte) 0xAA; img[at + 1] = 0x50; img[at + 2] = (byte) parts[i][0]; img[at + 3] = (byte) parts[i][1]; u32(img, at + 4, parts[i][2]); u32(img, at + 8, parts[i][3]); }
        u32(img, 0x10020, 0xABCD5432);
        Arrays.fill(img, 0x10050, 0x10070, (byte) 0);
        System.arraycopy(project.getBytes(), 0, img, 0x10050, project.length());
        return img;
    }

    static boolean same(Rom r, byte[] img, int from, int to) { return Arrays.equals(Arrays.copyOfRange(r.flash, from, to), Arrays.copyOfRange(img, from, to)); }
    static boolean all(Rom r, int from, int to, int v) { for (int i = from; i < to; i++) if (r.flash[i] != (byte) v) return false; return true; }

    static void p4Cycle(byte[] v1, byte[] v2) throws Exception {
        Rom r = p4(3, 2, false);
        EspRom.Plan p = flash(r, v1, EspRom.CHIP_P4, EspRom.AUTO);
        check(p.full && p.fresh && same(r, v1, 0x2000, v1.length), "第一次全量");
        check(all(r, 0, 0x2000, 0x5A), "前 8 KB 不能动");
        check(r.log.toString().equals(WDT_OFF + POWER + "50110008=0/4 " + RESET), "暂存器顺序和 esptool 不同：" + r.log);
        check((r.regs.get(0x50110008) & 4) == 0, "烧完要清掉强制下载");
        Arrays.fill(r.flash, 0x9000, 0x10000, (byte) 0x77);                      // 用户的键位和设定
        r.written = 0; r.powered = r.attached = false;
        p = flash(r, v1, EspRom.CHIP_P4, EspRom.AUTO);
        check(p.same && r.written == 0, "同版本不写");
        r.powered = r.attached = false;
        p = flash(r, v2, EspRom.CHIP_P4, EspRom.UPDATE);
        check(!p.full && p.regions.size() == 1 && p.regions.get(0).offset == 0x10000 && same(r, v2, 0x10000, v2.length), "只更新程式");
        check(all(r, 0x9000, 0x10000, 0x77), "更新要保留键位");
        r.powered = r.attached = false;
        p = flash(r, v2, EspRom.CHIP_P4, EspRom.FULL);
        check(p.full && all(r, 0x9000, 0x10000, 0xFF) && all(r, 0, 0x2000, 0x5A), "全量清掉键位");
    }

    public static void main(String[] a) throws Exception {
        byte[] v1 = fake(0x2000, EspRom.CHIP_P4, "p4_single", 2), v2 = fake(0x2000, EspRom.CHIP_P4, "p4_single", 3);
        p4Cycle(v1, v2);
        Rom r = p4(3, 2, true); flash(r, v1, EspRom.CHIP_P4, EspRom.AUTO);
        check(r.log.toString().equals(WDT_OFF + "501153fc=0 50110008=0/4 " + RESET), "v3.2 已上电：" + r.log);
        r = p4(3, 1, false); flash(r, v1, EspRom.CHIP_P4, EspRom.AUTO);
        check(r.log.toString().startsWith(WDT_OFF + POWER), "v3.1：" + r.log);
        check(EspRom.p4Problem(v1, 300).contains("v3.0") && EspRom.p4Problem(v1, 103) != null && EspRom.p4Problem(v1, 302) == null, "晶片版本");
        byte[] s3 = fake(0, EspRom.CHIP_S3, "touch_side", 4);
        check(EspRom.p4Problem(s3, 302) != null && EspRom.p4Problem(new byte[100], 302) != null, "S3 或坏掉的固件不能烧 P4");
        // S3 照旧：从 0 开始、暂存器是 S3 的
        r = new Rom(EspRom.CHIP_S3);
        EspRom.Plan p = flash(r, s3, EspRom.CHIP_S3, EspRom.AUTO);
        check(p.full && same(r, s3, 0, s3.length), "S3 全量");
        check(r.log.toString().equals("600080b0=50d83aa1 60008098=0 600080b0=0 600080b8=8f1d312a 600080b4=80000000 600080b8=0 "
                + "6000812c=0/1 600080b0=50d83aa1 6000809c=7d0 60008098=d0000102 600080b0=0 "), "S3 暂存器：" + r.log);
        if (a.length == 3) {                                                    // 真的固件
            byte[][] f = new byte[3][]; int[] at = {0x2000, 0x8000, 0x10000};
            for (int i = 0; i < 3; i++) f[i] = java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(a[i]));
            byte[] img = new byte[at[2] + f[2].length]; Arrays.fill(img, (byte) 0xFF);
            for (int i = 0; i < 3; i++) System.arraycopy(f[i], 0, img, at[i], f[i].length);
            byte[] next = img.clone(); next[next.length - 100] ^= 1;
            p4Cycle(img, next);
            System.out.println("真的 P4 固件（" + f[2].length / 1024 + " KB）跑过一轮");
        }
        System.out.println("烧录核心测试通过（P4、S3）");
    }
}
