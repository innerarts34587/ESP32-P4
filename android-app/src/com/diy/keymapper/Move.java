package com.diy.keymapper;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.SystemClock;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;

/**
 * 换包名（2026-12-16）。同一份程式编成两个 APP（build.sh 的 PKG）：
 *   旧包名 2.9.9：过渡版。从更新清单的 androidNew 拿新包名的 APP 来装；装好后让出 USB，只引导人打开新版。
 *   新包名 3.0.0 起：第一次打开时从旧版搬键位和设定（{@link MoveProvider}），再请人卸载旧版。
 * 两边都只认用同一把金钥签名的对方。
 */
final class Move {
    static final String OLD = "com.diy.keymapper", NEW = "com.hyc.computer";
    static final String AUTHORITY = OLD + ".move";
    /** 要搬的存档。boot 只搬「简化画面」，update 不搬（两个 APP 各看各的清单）。 */
    private static final String[] FILES = {"profiles", "hand", "flash", "screen", "boot"};

    private static long seenAt = -10_000;
    private static boolean seen;

    private Move() {}

    static boolean isNew(Context c) { return NEW.equals(c.getPackageName()); }

    private static boolean has(Context c, String pkg) {
        PackageManager pm = c.getPackageManager();
        return pm.checkSignatures(c.getPackageName(), pkg) == PackageManager.SIGNATURE_MATCH;       // 没装时是 SIGNATURE_UNKNOWN_PACKAGE
    }

    // ------------------------------------------------------------ 旧版这边

    /** 我是旧版，而且新版已经装好：该换人了。每秒会问好几次，记住 0.9 秒。 */
    static synchronized boolean done(Context c) {
        if (isNew(c)) return false;
        long now = SystemClock.elapsedRealtime();
        if (now - seenAt > 900) { seenAt = now; seen = has(c, NEW); }
        return seen;
    }

    static String dump(Context c) {
        Map<String, Map<String, ?>> all = new LinkedHashMap<>();
        for (String f : FILES) {
            Map<String, Object> m = new HashMap<>(c.getSharedPreferences(f, 0).getAll());
            if (f.equals("boot")) m.keySet().retainAll(java.util.Arrays.asList("safe", "safeFix27"));
            all.put(f, m);
        }
        return Moved.pack(all);
    }

    /** 打开另一个 APP；打不开回传 false。 */
    static boolean open(Context c, String pkg) {
        Intent i = c.getPackageManager().getLaunchIntentForPackage(pkg);
        if (i == null) return false;
        try { c.startActivity(i); return true; } catch (RuntimeException e) { return false; }
    }

    // ------------------------------------------------------------ 新版这边

    static boolean oldHere(Context c) { return isNew(c) && has(c, OLD); }

    /** 还没从旧版搬过来。一开始就没有旧版的（新用户）算搬完了，免得以后又装了旧版时盖掉这边的键位。 */
    static boolean pending(Context c) {
        if (!isNew(c)) return false;
        SharedPreferences p = c.getSharedPreferences("move", 0);
        if (p.getBoolean("done", false)) return false;
        if (has(c, OLD)) return true;
        skip(c);
        return false;
    }

    static void skip(Context c) { c.getSharedPreferences("move", 0).edit().putBoolean("done", true).commit(); }

    /** 搬资料，成功回传 true。要在 Store 建立之前（或之后重建画面）呼叫。有些手机会挡住背景启动旧版，最多等 4 秒。 */
    static boolean pull(Context c) {
        String[] got = {null};
        Thread t = new Thread(() -> {
            try (InputStream in = c.getContentResolver().openInputStream(Uri.parse("content://" + AUTHORITY + "/all"))) {
                ByteArrayOutputStream o = new ByteArrayOutputStream();
                byte[] b = new byte[16384];
                for (int n; in != null && (n = in.read(b)) > 0; ) o.write(b, 0, n);
                synchronized (got) { got[0] = o.toString("UTF-8"); }
            } catch (IOException | RuntimeException e) { android.util.Log.w("KM", "从旧版搬资料失败", e); }
        }, "move");
        t.start();
        try { t.join(4000); } catch (InterruptedException e) { return false; }
        String s;
        synchronized (got) { s = got[0]; }
        if (s == null) return false;
        Map<String, Map<String, Object>> all;
        try { all = Moved.unpack(s); } catch (IOException e) { return false; }
        for (String f : FILES) if (all.containsKey(f) && !write(c.getSharedPreferences(f, 0), all.get(f))) return false;
        Store.reload();
        skip(c);
        return true;
    }

    @SuppressWarnings("unchecked")
    private static boolean write(SharedPreferences p, Map<String, Object> m) {
        SharedPreferences.Editor e = p.edit();
        for (Map.Entry<String, Object> x : m.entrySet()) {
            String k = x.getKey();
            Object v = x.getValue();
            if (v instanceof String) e.putString(k, (String) v);
            else if (v instanceof Boolean) e.putBoolean(k, (Boolean) v);
            else if (v instanceof Integer) e.putInt(k, (Integer) v);
            else if (v instanceof Long) e.putLong(k, (Long) v);
            else if (v instanceof Float) e.putFloat(k, (Float) v);
            else if (v instanceof Set) e.putStringSet(k, (Set<String>) v);
        }
        return e.commit();
    }

    /** 打开系统的卸载画面，要使用者自己按确定。 */
    static void removeOld(Context c) {
        try { c.startActivity(new Intent(Intent.ACTION_DELETE, Uri.parse("package:" + OLD))); }
        catch (RuntimeException e) {
            c.startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + OLD)));
        }
    }
}
