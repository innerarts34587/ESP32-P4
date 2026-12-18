package com.diy.keymapper;

/** 弹簧动画的数学：会停下、不回弹的不会冲过头、速度能延续、橡皮筋越拉越紧。 */
public class SpringCheck {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    /** 回传停下所需秒数和最大值。 */
    private static float[] run(float response, float ratio, float from, float to, float v) {
        Spring s = new Spring(response, ratio, .001f, x -> {});
        s.value = from; s.target = to; s.velocity = v;
        float t = 0, max = from;
        while (!s.step(1 / 60f)) { t += 1 / 60f; max = Math.max(max, s.value); if (t > 10) break; }
        return new float[]{t, max};
    }

    public static void main(String[] a) {
        float[] r = run(.42f, 1, 0, 1, 0);
        check(r[0] < 1.2f && r[1] <= 1.001f, "不回弹的弹簧应在 1.2 秒内停下且不超过终点：" + r[0] + " " + r[1]);
        r = run(.34f, .78f, 0, 2, 0);
        check(r[0] < 1.5f && r[1] > 2 && r[1] < 2.15f, "标签透镜应有少量回弹：" + r[0] + " " + r[1]);
        // 手势放手的速度要延续：往终点方向甩，比静止出发更快到达一半
        Spring still = new Spring(.42f, 1, .001f, x -> {}), flung = new Spring(.42f, 1, .001f, x -> {});
        still.target = flung.target = 1; flung.velocity = 6;
        int a1 = 0, a2 = 0;
        while (still.value < .5f) { still.step(1 / 60f); a1++; }
        while (flung.value < .5f) { flung.step(1 / 60f); a2++; }
        check(a2 < a1, "放手速度没有延续");
        // 低帧率（每帧 1/24 秒）也要稳定
        Spring slow = new Spring(.3f, .6f, .001f, x -> {});
        slow.target = 1;
        int n = 0;
        while (!slow.step(1 / 24f) && n < 200) n++;
        check(n < 60 && Math.abs(slow.value - 1) < .01f, "低帧率不稳定");
        // 橡皮筋：单调递增、永远小于视窗尺寸、方向保留
        float last = 0;
        for (int x = 1; x < 5000; x += 7) { float y = Spring.rubber(x, 800); check(y > last && y < 800, "橡皮筋"); last = y; }
        check(Spring.rubber(-100, 800) == -Spring.rubber(100, 800) && Spring.rubber(0, 800) == 0, "橡皮筋方向");
        System.out.println("弹簧动画全部通过");
    }
}
