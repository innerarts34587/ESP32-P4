// 电脑端测试：./tests/run.sh
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../common/kmlink/kmlink.h"
#include "../input-side/components/kminput/hid_iface.h"
#include "../input-side/components/kminput/iface_order.h"
#include "../input-side/components/kminput/kbd_parser.h"
#include "../input-side/components/kminput/mouse_parser.h"
#include "../input-side/components/kminput/usb_watch.h"

static size_t unhex(const char *h, uint8_t *o)
{
    size_t n = strlen(h) / 2;
    for (size_t i = 0; i < n; i++) { unsigned v; sscanf(h + 2 * i, "%2x", &v); o[i] = v; }
    return n;
}

static void test_mouse(void)
{
    uint8_t d[512]; mouse_layout_t m; mouse_report_t r;
    // MCHOSE A5 V2 Ultra 的真实描述符
    size_t n = unhex("05010902a10185010901a1000509190129051500250195057501810295017503810105010930093116018026ff7f75109502810609381581257f750895018106050c0a38021581257f750895018106c0c0", d);
    assert(mouse_parse_descriptor(d, n, &m));
    assert(m.report_id == 1 && m.buttons.bit == 0 && m.buttons.size == 5);
    assert(m.x.bit == 8 && m.x.size == 16 && m.y.bit == 24 && m.y.size == 16);
    assert(m.wheel.bit == 40 && m.wheel.size == 8);
    uint8_t rep[] = {1, 0x11, 0x2C, 0x01, 0x0C, 0xFE, 0xFF, 0x00};   // 左键+前进, +300, -500, 滚轮 -1
    assert(mouse_decode(&m, rep, sizeof rep, &r));
    assert(r.buttons == 0x11 && r.dx == 300 && r.dy == -500 && r.wheel == -1);
    rep[0] = 2; assert(!mouse_decode(&m, rep, sizeof rep, &r));
    rep[0] = 1; assert(!mouse_decode(&m, rep, 3, &r));

    // 标准 Boot 鼠标（3 键、8 位、无 ID）
    n = unhex("05010902a1010901a100050919012903150025019503750181029501750581010501093009311581257f750895028106c0c0", d);
    assert(mouse_parse_descriptor(d, n, &m) && m.report_id == 0 && m.buttons.size == 3 && m.x.size == 8 && !m.wheel.size);
    uint8_t b[] = {1, 0xFF, 5};
    assert(mouse_decode(&m, b, 3, &r) && r.dx == -1 && r.dy == 5 && r.wheel == 0);

    // 12 位 X/Y
    n = unhex("05010902a1010901a100050919012908150025019508750181020501093009311601f826ff07750c95028106c0c0", d);
    assert(mouse_parse_descriptor(d, n, &m) && m.x.bit == 8 && m.x.size == 12 && m.y.bit == 20);
    uint8_t t[] = {0, 0xFE, 0x3F, 0x00};                             // x = -2, y = 3
    assert(mouse_decode(&m, t, 4, &r) && r.dx == -2 && r.dy == 3);
    // 2.4G 组合接收器：鼠标在 Report ID 6，前面还有其他集合
    n = unhex("050c0901a101850319002a3c031500263c03950175108100c005010980a101850205011981298315002501950375018102950175058101c005010906a101850105071500250119002977957875018102c005010902a10185060901a1000509190129031500250195057501810295017503810105010930093109381581257f750895038106c0c006ffff0901a10185050901150026ff00750895038102c0", d);
    assert(mouse_parse_descriptor(d, n, &m) && m.report_id == 6 && m.x.bit == 8 && m.y.bit == 16 && m.wheel.bit == 24);

    // 侧键分两段宣告（1..3 一段、4..5 一段）＋顶层集合标成 Pointer（0x00010001）的接收器／轨迹球
    n = unhex("05010901a10105091901290315002501950375018102190429059502750181029501750381010501093009311581257f750895028106c0", d);
    assert(mouse_parse_descriptor(d, n, &m) && m.buttons.bit == 0 && m.buttons.size == 5 && m.x.bit == 8 && m.y.bit == 16);
    uint8_t sb[] = {0x18, 4, 0xFC};                                  // 两个侧键按下, +4, -4
    assert(mouse_decode(&m, sb, sizeof sb, &r) && r.buttons == 0x18 && r.dx == 4 && r.dy == -4);

    // 键盘描述符不能误判成鼠标
    n = unhex("05010906a101050719e029e71500250195087501810295017508810395067508150026ff00050719002aff0081002501950575010508190129059102950175039103c0", d);
    assert(!mouse_parse_descriptor(d, n, &m));
    // 任意截断和随机资料都不能越界（配合 ASan）
    srand(1);
    for (int i = 0; i < 200000; i++) {
        size_t l = rand() % 64; uint8_t *p = malloc(l ? l : 1);
        for (size_t k = 0; k < l; k++) p[k] = rand();
        if (mouse_parse_descriptor(p, l, &m)) mouse_decode(&m, p, l, &r);
        free(p);
    }
}

static bool same(const kmlink_state_t *a, const kmlink_state_t *b)
{
    return a->session == b->session && a->seq == b->seq && a->mods == b->mods && !memcmp(a->keys, b->keys, 6) &&
           a->buttons == b->buttons && a->x == b->x && a->y == b->y && a->wheel == b->wheel && a->flags == b->flags && a->diag == b->diag;
}

static void test_link(void)
{
    kmlink_rx_t rx = {0}; kmlink_state_t prev, s = {7, 1, 2, {4, 0xA5, 0x5A, 0xA5}, 3, 0xA55A, 65535, 9, 3, 5}, r;
    uint8_t f[KMLINK_FRAME_LEN]; int ok = 0;
    kmlink_encode(&s, f);
    for (int i = 0; i < KMLINK_FRAME_LEN; i++) if (kmlink_feed(&rx, f[i], &r)) ok++;
    assert(ok == 1 && same(&s, &r));

    // 随机杂讯、掉 byte、坏 byte：不能解出错误的帧，线路恢复后必须重新同步
    srand(2); int good = 0, late = 0, bad_frames = 0, clean = 0;
    for (int i = 0; i < 100000; i++) {
        prev = s; s.seq = i; s.x = rand(); s.y = rand(); s.keys[2] = rand(); kmlink_encode(&s, f);
        int mode = rand() % 10, at = rand() % KMLINK_FRAME_LEN;
        if (mode > 1) clean++;
        if (mode == 1) f[at] ^= 1 << (rand() % 8);
        for (int k = 0; k < KMLINK_FRAME_LEN; k++) {
            if (mode == 0 && k == at) continue;
            if (kmlink_feed(&rx, f[k], &r)) { if (same(&s, &r)) good++; else if (same(&prev, &r)) late++; else bad_frames++; }
        }
    }
    printf("link: 干净帧 %d，收到 %d，迟到但内容正确 %d，错误帧 %d\n", clean, good, late, bad_frames);
    assert(bad_frames == 0 && good > clean * 85 / 100);
}

static void test_kbd(void)
{
    uint8_t d[512], mods = 0, k[6] = {0}; kbd_layout_t m;
    // 标准 6 键键盘
    size_t n = unhex("05010906a101050719e029e71500250195087501810295017508810395067508150026ff00050719002aff0081002501950575010508190129059102950175039103c0", d);
    assert(kbd_parse_descriptor(d, n, &m) && !m.has_id);
    const uint8_t a[] = {0x02, 0, 0x1A, 0x04, 0, 0, 0, 0};                       // Shift + W + A
    assert(kbd_decode(&m, a, 8, &mods, k) && mods == 2 && k[0] == 0x1A && k[1] == 4 && !k[2]);
    const uint8_t over[] = {0x02, 0, 1, 1, 1, 1, 1, 1};                          // 按太多键：保留上一次
    assert(kbd_decode(&m, over, 8, &mods, k) && k[0] == 0x1A);
    const uint8_t up[8] = {0};
    assert(kbd_decode(&m, up, 8, &mods, k) && !mods && !k[0]);

    // 2.4G 组合接收器：键盘在 Report ID 5，修饰键 8 位元＋120 键位元图；同一份描述符里也有鼠标
    n = unhex("050c0901a101850319002a3c031500263c03950175108100c005010980a101850205011981298315002501950375018102950175058101c005010906a101850105071500250119002977957875018102c005010902a10185060901a1000509190129031500250195057501810295017503810105010930093109381581257f750895038106c0c006ffff0901a10185050901150026ff00750895038102c0", d);
    mouse_layout_t mm;
    assert(kbd_parse_descriptor(d, n, &m) && m.has_id && m.n == 1 && m.f[0].id == 1 && mouse_parse_descriptor(d, n, &mm));
    uint8_t r[16] = {1}; r[1 + 0x1A / 8] = 1 << (0x1A % 8); r[1 + 0x2C / 8] |= 1 << (0x2C % 8);       // W、空格
    mods = 2;                                                                                       // 这份报告没有修饰键：不能动
    assert(kbd_decode(&m, r, sizeof r, &mods, k) && k[0] == 0x1A && k[1] == 0x2C && !k[2] && mods == 2);
    r[0] = 6; assert(!kbd_decode(&m, r, sizeof r, &mods, k) && k[0] == 0x1A);                        // 鼠标的报告

    // 修饰键和全键无冲位元图在同一份、带 Report ID
    n = unhex("05010906a1018501050719e029e71500250175019508810205071900296f95708102c0", d);
    assert(kbd_parse_descriptor(d, n, &m) && m.n == 2);
    uint8_t q[16] = {1, 0x01}; for (int u = 4; u < 12; u++) q[2 + u / 8] |= 1 << (u % 8);             // Ctrl + 8 个字母：只留 6 个
    assert(kbd_decode(&m, q, 16, &mods, k) && mods == 1 && k[0] == 4 && k[5] == 9);

    // 鼠标、媒体键、电源键不能当成键盘
    n = unhex("05010902a1010901a100050919012903150025019503750181029501750581010501093009311581257f750895028106c0c0", d);
    assert(!kbd_parse_descriptor(d, n, &m));
    n = unhex("05010980a101850205011981298315002501950375018102950175058101c0", d);
    assert(!kbd_parse_descriptor(d, n, &m));
    srand(3);
    for (int i = 0; i < 200000; i++) {                                           // 真的描述符随机改坏，配合 ASan
        uint8_t src[256]; size_t l = unhex("05010906a1018501050719e029e71500250175019508810205071900296f95708102c0", src);
        for (int e = rand() % 6; e > 0; e--) src[rand() % l] = rand();
        l = 1 + rand() % l;
        uint8_t *p = malloc(l); memcpy(p, src, l);
        if (kbd_parse_descriptor(p, l, &m)) kbd_decode(&m, p, rand() % (l + 1), &mods, k);
        free(p);
    }
}

// 无线接收器（2026-12-15 很多用户反馈无线键鼠用不了）：每个介面怎么读
static void test_iface(void)
{
    uint8_t d[512]; hid_iface_t f; hid_state_t s;
    // 1. 键鼠套装：介面 0 标准 Boot 键盘，介面 1 非 Boot（鼠标 ID 1，16 位位移＋媒体键 ID 3＋电源键 ID 4）
    size_t n = unhex("05010906a101050719e029e71500250195087501810295017508810395067508150026ff00050719002aff0081002501950575010508190129059102950175039103c0", d);
    assert(hid_iface_boot_keyboard(&f, d, n) && f.kbd && f.fixed && !f.mouse);              // 一般键盘照旧切 Boot
    s = (hid_state_t){0};
    const uint8_t key[8] = {0x02, 0, 0x1A, 0, 0, 0, 0, 0};
    assert(!hid_iface_input(&f, key, 8, &s) && s.mods == 2 && s.keys[0] == 0x1A);
    const char *recv = "05010902a10185010901a1000509190129051500250195057501810295017503810105010930093116018026ff7f75109502810609381581257f750895018106c0c0"
                       "050c0901a1018503150026ff0219002aff02751095018100c0"
                       "05010980a10185041500250175019503098109820983810295058101c0";
    n = unhex(recv, d);
    assert(!hid_iface_other(&f, d, n, true, true));                                          // 键鼠都有了：不占通道
    assert(hid_iface_other(&f, d, n, true, false) && f.mouse && !f.kbd);                      // 旧版整个设备有 Boot 就跳过
    assert(!hid_iface_other(&f, d, n, false, true));                                         // 媒体键、电源键不算键盘
    hid_iface_other(&f, d, n, true, false);
    s = (hid_state_t){0};
    const uint8_t mv[] = {1, 0x01, 0xFE, 0xFF, 0x03, 0x00, 0xFF};
    assert(hid_iface_input(&f, mv, sizeof mv, &s) && s.buttons == 1 && s.dx == -2 && s.dy == 3 && s.wheel == -1);
    const uint8_t vol[] = {3, 0xE9, 0x00};
    assert(!hid_iface_input(&f, vol, sizeof vol, &s) && s.dx == -2 && s.buttons == 1);       // 媒体键不影响鼠标

    // 2. 键盘和鼠标在同一个 Boot 键盘介面（键盘 ID 1、鼠标 ID 6）：不能切 Boot，两种都要
    n = unhex("050c0901a101850319002a3c031500263c03950175108100c005010980a101850205011981298315002501950375018102950175058101c005010906a101850105071500250119002977957875018102c005010902a10185060901a1000509190129031500250195057501810295017503810105010930093109381581257f750895038106c0c006ffff0901a10185050901150026ff00750895038102c0", d);
    assert(!hid_iface_boot_keyboard(&f, d, n) && f.kbd && f.mouse && !f.fixed);
    s = (hid_state_t){0};
    uint8_t r[16] = {1}; r[1 + 0x1A / 8] = 1 << (0x1A % 8);
    assert(!hid_iface_input(&f, r, sizeof r, &s) && s.keys[0] == 0x1A);
    const uint8_t m6[] = {6, 0x01, 0xFE, 0x03, 0x01};
    assert(hid_iface_input(&f, m6, sizeof m6, &s) && s.dx == -2 && s.dy == 3 && s.wheel == 1 && s.keys[0] == 0x1A);

    // 3. Boot 键盘带 Report ID：不理会切 Boot 的接收器会送 9 byte，旧版把 ID 当成修饰键（像一直按著 Ctrl）
    n = unhex("05010906a1018501050719e029e715002501750195088102950175088103950675081500" "26ff0019002aff008100c0", d);
    assert(!hid_iface_boot_keyboard(&f, d, n) && f.kbd && !f.mouse && !f.fixed);
    s = (hid_state_t){0};
    const uint8_t k9[] = {1, 0x02, 0, 0x04, 0, 0, 0, 0, 0};
    hid_iface_input(&f, k9, sizeof k9, &s);
    assert(s.mods == 2 && s.keys[0] == 4 && !s.keys[1]);

    // 4. 没有 Report ID 的全键无冲键盘宣称 Boot、却不理会切换：收到的不是 8 byte 就照描述符读
    n = unhex("05010906a101050719e029e7150025017501950881021900297795788102c0", d);
    assert(hid_iface_boot_keyboard(&f, d, n) && f.fixed && f.parsed);
    s = (hid_state_t){0};
    uint8_t q[16] = {0x01}; q[1 + 0x16 / 8] |= 1 << (0x16 % 8);                               // Ctrl + S
    hid_iface_input(&f, q, sizeof q, &s);
    assert(s.mods == 1 && s.keys[0] == 0x16);
    const uint8_t b8[8] = {0x04, 0, 0x07, 0, 0, 0, 0, 0};                                     // 有切成 Boot 时照 8 byte
    hid_iface_input(&f, b8, 8, &s);
    assert(s.mods == 4 && s.keys[0] == 7);
    const uint8_t roll[8] = {0, 0, 1, 1, 1, 1, 1, 1};                                         // 按太多键：保留上一次
    hid_iface_input(&f, roll, 8, &s);
    assert(s.keys[0] == 7);

    // 5. 看不懂的鼠标描述符：Boot 格式
    n = unhex("06ffff0901a10185050901150026ff00750895038102c0", d);
    assert(hid_iface_boot_mouse(&f, d, n) && f.mouse && f.layout.x.size == 8);
    s = (hid_state_t){0};
    const uint8_t bm[3] = {0x02, 0x05, 0xFB};
    assert(hid_iface_input(&f, bm, 3, &s) && s.buttons == 2 && s.dx == 5 && s.dy == -5);
    assert(hid_iface_boot_mouse(&f, NULL, 0) && f.layout.x.size == 8);                       // 没有描述符也用 Boot

    srand(5);                                                                                 // 随机改坏描述符和报告，配合 ASan
    for (int i = 0; i < 100000; i++) {
        uint8_t src[256]; size_t l = unhex(recv, src);
        for (int e = rand() % 6; e > 0; e--) src[rand() % l] = rand();
        l = 1 + rand() % l;
        uint8_t *p = malloc(l); memcpy(p, src, l);
        switch (i % 3) {
        case 0: hid_iface_boot_keyboard(&f, p, l); break;
        case 1: hid_iface_boot_mouse(&f, p, l); break;
        default: hid_iface_other(&f, p, l, rand() & 1, rand() & 1); break;
        }
        hid_iface_input(&f, p, rand() % (l + 1), &s);
        free(p);
    }
}

// 每 250 ms 看一次，回传第一次要求重新连接的时间（-1 = 没有）
static int run(usb_watch_t *w, usb_seen_t s, uint32_t *t, int ms, uint8_t *d)
{
    for (int i = 0; i < ms; i += 250) { *t += 250; if (usb_watch(w, &s, *t, d)) return i + 250; }
    return -1;
}

static void test_watch(void)
{
    usb_watch_t w = {0}; uint32_t t = 0; uint8_t d;
    const usb_seen_t none = {.idle = true}, stuck = {.conn = true, .idle = true, .devices = 1, .channels = 1},
        hub = {.conn = true, .idle = true, .devices = 1, .ready = 1, .hubs = 1, .channels = 2},
        both = {.conn = true, .kbd = true, .mouse = true, .devices = 3, .ready = 3, .channels = 6};
    // 没插东西：说没有设备，不重试
    assert(run(&w, none, &t, 1000, &d) < 0 && d == KMLINK_D_TRYING);
    assert(run(&w, none, &t, 60000, &d) < 0 && d == KMLINK_D_NONE);
    // 识别失败：4 秒后重试，之后一直试，间隔变长
    assert(run(&w, stuck, &t, 9000, &d) <= 4250 && d == KMLINK_D_TRYING);
    int n = 1; uint32_t t0 = t;
    while (t - t0 < 300000) if (run(&w, stuck, &t, 1000, &d) > 0) n++;
    assert(d == KMLINK_D_FAILED && n >= 10 && n <= 20);
    // 重新连接时短暂没有东西，不能说成「没插」
    assert(run(&w, none, &t, 1000, &d) < 0 && d == KMLINK_D_TRYING);
    // 认到了就停
    assert(run(&w, both, &t, 60000, &d) < 0 && d == KMLINK_D_OK);
    // Hub 一个个认：每次多一个设备就重新计时，不能打断
    w = (usb_watch_t){0}; t = 0;
    for (int i = 1; i <= 6; i++) { usb_seen_t s = hub; s.devices = s.ready = i; assert(run(&w, s, &t, 3500, &d) < 0); }
    // 只有 Hub、不是键鼠、通道用完、过流
    w = (usb_watch_t){0}; t = 0; run(&w, hub, &t, 9000, &d); usb_watch(&w, &hub, t += 250, &d); assert(d == KMLINK_D_HUB_ONLY);
    usb_seen_t s = hub; s.hubs = 0; usb_watch(&w, &s, t += 250, &d); assert(d == KMLINK_D_NOT_HID);
    s.channels = 8; usb_watch(&w, &s, t += 250, &d); assert(d == KMLINK_D_FULL);
    s.over = true; assert(run(&w, s, &t, 60000, &d) < 0 && d == KMLINK_D_OVERCURRENT);
    // 只接键盘（正常用法）：永远不重试
    w = (usb_watch_t){0}; t = 0;
    s = (usb_seen_t){.conn = true, .kbd = true, .idle = true, .devices = 1, .ready = 1, .channels = 2};
    assert(run(&w, s, &t, 600000, &d) < 0 && d == KMLINK_D_OK);
    // 键盘能用、鼠标识别失败：闲著才重试，最多两次；正在用就不打断
    s.devices = 3; s.hubs = 1; s.ready = 2;
    s.idle = false; n = 0; t0 = t;                         // 第一次不等闲著，之后正在用就不打断
    while (t - t0 < 600000) if (run(&w, s, &t, 1000, &d) > 0) n++;
    assert(n == 1 && d == KMLINK_D_FAILED);
    s.idle = true; n = 0; t0 = t;
    while (t - t0 < 600000) if (run(&w, s, &t, 1000, &d) > 0) n++;
    assert(n == 1);
    // Hub 上的鼠标识别失败：驱动已经删掉设备（设备数 = 完成数），靠 fails 才知道。以前会说正常、不重试
    w = (usb_watch_t){0};
    s = (usb_seen_t){.conn = true, .kbd = true, .idle = true, .devices = 2, .ready = 2, .hubs = 1, .channels = 4, .fails = 1};
    assert(run(&w, s, &t, 9000, &d) > 0 && d == KMLINK_D_FAILED);
    s.fails = 0; assert(run(&w, s, &t, 600000, &d) < 0 && d == KMLINK_D_OK);
    // 空的 Hub：试三次就停，不要让灯一直闪；有识别失败的就一直试
    w = (usb_watch_t){0}; n = 0; t0 = t;
    while (t - t0 < 600000) if (run(&w, hub, &t, 1000, &d) > 0) n++;
    assert(n == 3 && d == KMLINK_D_HUB_ONLY);
    s = hub; s.fails = 1; n = 0; t0 = t;
    while (t - t0 < 600000) if (run(&w, s, &t, 1000, &d) > 0) n++;
    assert(n > 10 && d == KMLINK_D_FAILED);
    // 哪些设备要接：键鼠、Hub 要，读卡器（大容量储存）、网卡不要；坏掉的描述符不能读过头
    static const uint8_t kb[] = {9, 2, 34, 0, 1, 1, 0, 0xA0, 50, 9, 4, 0, 0, 1, 3, 1, 1, 0, 9, 0x21, 0x11, 1, 0, 1, 0x22, 63, 0, 7, 5, 0x81, 3, 8, 0, 10},
        hubc[] = {9, 2, 25, 0, 1, 1, 0, 0xE0, 50, 9, 4, 0, 0, 1, 9, 0, 0, 0, 7, 5, 0x81, 3, 1, 0, 12},
        card[] = {9, 2, 32, 0, 1, 1, 0, 0x80, 250, 9, 4, 0, 0, 2, 8, 6, 80, 0, 7, 5, 0x81, 2, 64, 0, 0, 7, 5, 2, 2, 64, 0, 0};
    assert(usb_config_useful(kb, sizeof kb) && usb_config_useful(hubc, sizeof hubc) && !usb_config_useful(card, sizeof card));
    assert(!usb_config_useful(kb, 12) && !usb_config_useful(kb, 0) && !usb_config_useful((const uint8_t[]){0, 4, 3}, 3));
    s = (usb_seen_t){.conn = true, .kbd = true, .idle = true, .devices = 3, .ready = 2, .hubs = 1};
    s.channels = 8; assert(run(&w, s, &t, 9000, &d) > 0 && d == KMLINK_D_FULL);              // 重来一次，真正的键鼠会先拿到通道
    // 时间回绕
    w = (usb_watch_t){0}; t = UINT32_MAX - 1000; usb_watch(&w, &stuck, t, &d);
    assert(run(&w, stuck, &t, 9000, &d) == 4000);
}

// 一个设备一直识别失败时，重新连接会让键盘也消失再回来。次数要算在一起，不能每次清零（2026-12-17 修：以前键盘每 6 秒断一次，没有上限）
static int reconnects(bool idle, int ms, bool fixed_later)
{
    usb_watch_t w = {0}; uint8_t d = 0; int n = 0; uint32_t t = 0, up = 0;
    while (t < (uint32_t)ms) {
        const uint32_t e = t - up;
        usb_seen_t s = {.conn = e > 300, .idle = idle};
        if (e > 700) s.devices = s.ready = s.hubs = 1;
        if (e > 1300) { s.devices = s.ready = 2; s.kbd = true; }
        if (e > 1800) { if (fixed_later && n) { s.devices = s.ready = 3; s.mouse = true; } else s.fails = 1; }
        s.channels = s.devices + s.hubs + s.kbd + s.mouse;
        if (usb_watch(&w, &s, t, &d)) { n++; t += 900; up = t; }
        t += 250;
    }
    assert(d == (fixed_later ? KMLINK_D_OK : KMLINK_D_FAILED));
    return n;
}

static void test_watch_loop(void)
{
    assert(reconnects(false, 600000, false) == 1);         // 正在用：只试一次
    assert(reconnects(true, 600000, false) == 2);          // 闲著：最多两次
    assert(reconnects(true, 600000, true) == 1);           // 第二次就认到了：停
    // 用户拔掉坏的、换一个也失败：重新计次数，要再试
    usb_watch_t w = {0}; uint32_t t = 0; uint8_t d;
    usb_seen_t s = {.conn = true, .kbd = true, .idle = true, .devices = 3, .ready = 3, .hubs = 1, .channels = 5, .fails = 1};
    for (int i = 0; i < 2; i++) assert(run(&w, s, &t, 60000, &d) > 0);
    assert(run(&w, s, &t, 600000, &d) < 0);
    s.devices = s.ready = 2; usb_watch(&w, &s, t += 250, &d);
    assert(run(&w, s, &t, 9000, &d) > 0);

    // 输出端点拿掉、间隔 0 改 10；长度不变，其他设备的端点不动
    uint8_t c[] = {9, 2, 64, 0, 2, 1, 0, 0xA0, 50, 9, 4, 0, 0, 2, 3, 1, 1, 0, 9, 0x21, 0x11, 1, 0, 1, 0x22, 63, 0, 7, 5, 0x02, 3, 8, 0, 4, 7, 5, 0x81, 3, 8, 0, 0,
                   9, 4, 1, 0, 2, 8, 6, 80, 0, 7, 5, 0x83, 2, 64, 0, 0, 7, 5, 4, 2, 64, 0, 0};
    uint8_t want[sizeof c]; memcpy(want, c, sizeof c);
    want[13] = 1; want[28] = 0xFF; want[40] = 10;
    usb_config_trim(c, sizeof c); assert(!memcmp(c, want, sizeof c));
    usb_config_trim(c, sizeof c); assert(!memcmp(c, want, sizeof c));                        // 再做一次也一样
    srand(9);
    for (int i = 0; i < 100000; i++) {
        size_t l = 1 + rand() % sizeof c; uint8_t *p = malloc(l); memcpy(p, c, l);
        for (int e = rand() % 5; e > 0; e--) p[rand() % l] = rand();
        usb_config_trim(p, l); free(p);
    }
}

// 通道有限时谁先开。一个设备的介面用字串表示：K、M = 标准键盘、鼠标，m = 非标准的鼠标，x = 看不懂的；小写 f 接在后面 = 假的，不会送资料
typedef struct { iface_info_t w[12], o[6]; char wt[12], ot[6]; bool wf[12], of[6], done[12]; int n, used; } sim_t;

static void sim_plug(sim_t *s, const char *dev, uint8_t addr)
{
    s->used++;
    bool first = true;
    for (; *dev; dev++) {
        const bool boot = *dev == 'K' || *dev == 'M';
        s->w[s->n] = (iface_info_t){.addr = addr, .used = true, .boot = boot, .first = boot && first, .kbd = *dev == 'K', .mouse = *dev == 'M'};
        if (boot) first = false;
        s->wt[s->n] = *dev;
        if (dev[1] == 'f') { s->wf[s->n] = true; dev++; }
        s->n++;
    }
}

static bool sim_open(sim_t *s)                             // 同 main.c 的 open_waiting，通道 8 个
{
    bool skip[12] = {0}, opened = false;
    while (true) {
        int best = -1, rank = 9;
        for (int i = 0; i < s->n; i++) if (s->w[i].used && !skip[i]) {
            int r = iface_rank(s->w, s->n, i, s->o, 6);
            if (r < 0) s->w[i].used = false;
            else if (r < rank) { best = i; rank = r; }
        }
        if (best < 0) return opened;
        skip[best] = true;
        int f = 0;
        while (f < 6 && s->o[f].used) f++;
        if (f == 6 || s->used >= 8) {
            int v = iface_victim(&s->w[best], rank, s->o, 6);
            if (v >= 0) { assert(!s->o[v].seen); s->o[v].used = false; s->used--; skip[best] = false; }
            continue;
        }
        s->w[best].used = false;
        bool k = s->wt[best] == 'K', m = s->wt[best] == 'M', hk, hm;
        if (s->wt[best] == 'm') { iface_have(&s->w[best], s->o, 6, &hk, &hm); m = !hm; }
        if (!k && !m) continue;
        s->o[f] = (iface_info_t){.addr = s->w[best].addr, .used = true, .boot = s->w[best].boot, .kbd = k, .mouse = m, .real_kbd = k && rank < 2, .real_mouse = m && rank < 2};
        s->of[f] = s->wf[best];
        s->used++;
        opened = true;
    }
}

static void sim_use(sim_t *s, uint8_t addr)                // 用户动了这个设备的键盘和鼠标
{
    for (int i = 0; i < 6; i++) if (s->o[i].used && !s->of[i] && s->o[i].addr == addr) {
        s->o[i].seen = true; s->o[i].real_kbd |= s->o[i].kbd; s->o[i].real_mouse |= s->o[i].mouse;
    }
}

static bool works(const sim_t *s, uint8_t addr, bool mouse)
{
    for (int i = 0; i < 6; i++) if (s->o[i].used && !s->of[i] && s->o[i].addr == addr && (mouse ? s->o[i].mouse : s->o[i].kbd)) return true;
    return false;
}

static void test_order(void)
{
    static const struct { int hubs; const char *a, *b; } CASES[] = {
        {1, "K", "M"}, {2, "K", "M"},
        {1, "KMfx", "m"}, {2, "KMfx", "m"},                // 电竞键盘带假鼠标＋非标准的真鼠标：以前真鼠标永远不开
        {2, "KMfx", "M"}, {2, "KxMf", "MKfx"}, {1, "KMf", "MKf"},
        {2, "xK", "xM"},                                   // 标准介面不是第一个
        {1, "KMfx", "x m"},
    };
    for (unsigned c = 0; c < sizeof CASES / sizeof *CASES; c++) for (int order = 0; order < 2; order++) {
        const char *a = CASES[c].a, *b = CASES[c].b;
        // 开机时都插著
        sim_t s = {.used = 2 * CASES[c].hubs};
        sim_plug(&s, order ? b : a, order ? 2 : 1); sim_plug(&s, order ? a : b, order ? 1 : 2);
        sim_open(&s);
        assert(works(&s, 1, false) && works(&s, 2, true) && s.used <= 8);
        // 先插一个、用过了，再插另一个
        s = (sim_t){.used = 2 * CASES[c].hubs};
        sim_plug(&s, order ? b : a, order ? 2 : 1); sim_open(&s); sim_use(&s, order ? 2 : 1);
        if (s.used >= 8) continue;                         // 连新设备都认不了：usb_watch 会重新连接，变成上面那种
        sim_plug(&s, order ? a : b, order ? 1 : 2); sim_open(&s);
        assert(works(&s, 1, false) && works(&s, 2, true) && s.used <= 8);
    }
    // 键鼠套装接收器单独用，标准和非标准的鼠标都要开
    sim_t s = {.used = 2}; sim_plug(&s, "KMx", 1); sim_open(&s); assert(works(&s, 1, false) && works(&s, 1, true));
    s = (sim_t){.used = 2}; sim_plug(&s, "Km", 1); sim_open(&s); assert(works(&s, 1, false) && works(&s, 1, true));
    // 两层扩展坞＋有线键盘＋无线接收器：通道刚好不够。在有线键盘按过键，就把接收器没用过的键盘让给它的鼠标
    for (int order = 0; order < 2; order++) for (int std = 0; std < 2; std++) {
        s = (sim_t){.used = 4};
        if (order) sim_plug(&s, "KMf", 1);
        sim_plug(&s, std ? "KMx" : "Km", 2);
        if (!order) sim_plug(&s, "KMf", 1);
        sim_open(&s); assert(works(&s, 1, false) && works(&s, 2, false) && !works(&s, 2, true));
        assert(!sim_open(&s));                             // 还没有证据：不动
        sim_use(&s, 1); sim_open(&s);
        assert(works(&s, 1, false) && works(&s, 2, true) && s.used <= 8);
    }
}

int main(void) { test_mouse(); test_kbd(); test_iface(); test_link(); test_watch(); test_watch_loop(); test_order(); puts("全部通过"); }
