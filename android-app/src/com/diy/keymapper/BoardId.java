package com.diy.keymapper;

import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/**
 * 板号：从晶片 MAC 算出来、不会变的 24 位十六进位。板子的 USB 序号可以设成每次插电都换（touch-side/main/usbid.h），
 * 所以烧录前认板改比这个。只用来防止刷错板子，不是加密或身分验证。
 */
final class BoardId {
    static final int REQ = 0x4E, LEN = 24, B = 2, P4 = 3;

    /** MAC（12 位十六进位）→ 板号；不是 MAC（例如每次更换的序号）回传 null。 */
    static String of(String mac) {
        if (mac == null || !mac.matches("[0-9A-Fa-f]{12}")) return null;
        try {
            MessageDigest h = MessageDigest.getInstance("SHA-256");
            h.update(new byte[]{'C', 'H', 'Y', '-', 'B', '-', 'v', '1'});
            for (int i = 0; i < 12; i += 2) h.update((byte) Integer.parseInt(mac.substring(i, i + 2), 16));
            return hex(h.digest(), 0);
        } catch (NoSuchAlgorithmException e) { throw new IllegalStateException(e); }
    }

    static boolean p4Name(String name) {
        return "Input Bridge P4".equals(name) || (name != null && name.matches("HYA[0-9A-F]{4} P4"));
    }

    // 不需 Android API，让所有 VID/PID、介面与板型组合可在主机端测试。
    // hid 看第一个介面，vendor 看最后一个。
    static int candidate(int vid, int pid, String name, int count, boolean hid, boolean vendor) {
        int mode = UsbPairs.mode(vid, pid);
        if (mode < 0) return -1;
        boolean original = vid == 0x303A && (pid == 0x4010 || pid == 0x4015);
        if (original && !p4Name(name)) return mode; // 保留旧 S3 的列举路径
        if (!p4Name(name) && !"Input Bridge".equals(name) &&
                (name == null || !name.matches("HYA[0-9A-F]{4}"))) return -1;
        if (mode == 3) mode = count == 2 ? 0 : 1;
        // 2026-12-14 以前的 P4 固件（固件库那版）多报一个鼠标键盘介面，共三个：只有原始配对＋原始名称才放行，连线后照样核对身分
        boolean old = original && mode == 0 && count == 3 && "Input Bridge P4".equals(name);
        if (!hid || count != (mode == 0 ? 2 : 1) && !old || (mode == 0 && !vendor)) return -1;
        return mode;
    }

    static String verified(byte[] data, int n, int vid, int pid, String name, String serial, int mode) {
        if (mode != 0 && mode != 1) return null;
        int allowed = UsbPairs.mode(vid, pid);
        if (allowed != 3 && mode != allowed) return null;
        String macId = of(serial);
        // 只有原始名称、原始配对和 MAC 序号的旧韧体可在查询不支援时退回旧路径。
        if (n < 0 && vid == 0x303A && (pid == 0x4010 || pid == 0x4015) &&
                ("Input Bridge".equals(name) || "Input Bridge P4".equals(name))) return macId;
        String id = parse(data, n, p4Name(name) ? P4 : B);
        if (id == null || data[7] != mode || (macId != null && !id.equals(macId))) return null;
        return id;
    }

    static String parse(byte[] d, int n) { return parse(d, n, B); }

    /** 板子对唯读查询的回复 → 板号；长度、格式不对，或板型不是 type（B、P4）都回传 null。 */
    static String parse(byte[] d, int n, int type) {
        if (d == null || d.length < LEN || n != LEN || d[0] != 'C' || d[1] != 'H' || d[2] != 'Y' || d[3] != 'B' || d[4] != 1 || d[5] != LEN || d[6] != type || (d[7]&255)>1 || (d[8]&255)>1 || d[10]!=0 || d[11]!=0) return null;
        return hex(d, 12);
    }

    private static String hex(byte[] d, int from) {
        StringBuilder s = new StringBuilder();
        for (int i = from; i < from + 12; i++) s.append(String.format("%02X", d[i] & 0xFF));
        return s.toString();
    }

    private BoardId() {}
}
