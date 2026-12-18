// iOS／iPadOS 多指防卡视角与低顿挫回归／压力测试：
// 直接撷取 touch-side/main/usb.c 的 send_pad 搭配 touch-side/main/ios_look.h 与 mapper.c 实测：
//   1. 任何情况下送出的报告绝不出现刚好 3 指（避免 iOS 辅助使用「缩放」三指手势整组取消）。
//   2. 进入三指以上（W+Q、左键+Q、W+左键，不论先滑后按、先按后滑、同毫秒按下、USB 忙延迟）时：
//      - 视角指的按下（0->1）绝不与任何垫底指的按下落在同一份报告，且垫底必已提前落定；
//      - 视角指按住期间（含双指接力换手、单指稳定换手、加按左键开火再放开 4->3 指），垫底指绝不中途重按抢走《和平精英》视角控制权。
//   3. 低顿挫验证：先滑视角再按第 2 键（含单指稳定模式）从抬手到首笔 USB 位移报告 <= 28ms（消除旧版 ~73ms 顿挫），
//      分两份 USB 报告线性补回位移不瞬移、总位移 100% 守恒；压枪微停／折返（60~250ms）不误抬手。
//   4. 6 指随机乱按 + 30% USB 忙碌下，垫底格与真按键格切换必先送 Tip=0 放开，绝不跨座标硬拖。
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mapper.h"
#include "../touch-side/main/ios_look.h"

#define IOS_FINGERS 7
#define RID_IOS_PAD 2
#define RID_IOS_ABS 3
#define KEEPALIVE_MS 20

static bool ios = true, net = false;
static uint32_t T, stat_busy, stat_gap, stat_downs;
static uint32_t pad_log_w, pad_merged;
#define PAD_LOG_N 128
static struct { uint32_t ms; uint8_t mask, forced; } pad_log[PAD_LOG_N];

static int usb_busy_pct;
static uint32_t usb_block_until;
static bool tud_mounted(void) { return true; }
static bool tud_hid_n_ready(int i)
{
    (void)i;
    if (T < usb_block_until) return false;
    return (rand() % 100) >= usb_busy_pct;
}
static int64_t esp_timer_get_time(void) { return (int64_t)T * 1000LL; }
static bool tud_hid_n_report(int i, int id, const void *r, int n);

#include "pad.inc"

static int report_hist[8];
static bool prev_tip[IOS_FINGERS];
static bool prev_is_dummy[IOS_FINGERS];
static int cur_look_mode;
static uint8_t cur_retap_ms = IOS_LOOK_RETAP_DEFAULT;
static bool check_camera_law;
static float total_look_travel;
static float last_report_look_step;
static uint32_t last_look_move_ms;
static uint16_t prev_look_x[3], prev_look_y[3];

#define ABS_LOG_MAX 256
static abs_mouse_report_t abs_log[ABS_LOG_MAX];
static int abs_log_n;

static bool is_dummy_pos(uint16_t x, uint16_t y)
{
    return (abs((int)x - (int)dummy_x[0]) <= 2 && abs((int)y - (int)dummy_y[0]) <= 2) ||
           (abs((int)x - (int)dummy_x[1]) <= 2 && abs((int)y - (int)dummy_y[1]) <= 2);
}

static bool tud_hid_n_report(int i, int id, const void *v, int size)
{
    (void)i;
    if (id == RID_IOS_ABS) {
        assert(size == sizeof(abs_mouse_report_t));
        if (abs_log_n < ABS_LOG_MAX) abs_log[abs_log_n++] = *(const abs_mouse_report_t *)v;
        return true;
    }
    assert(id == RID_IOS_PAD && size == sizeof(pad_report_t));
    const pad_report_t *r = (const pad_report_t *)v;

    int active = 0;
    for (int k = 0; k < IOS_FINGERS; k++) {
        if (r->f[k].flags & 1) active++;
    }
    assert(active != 3); // 铁律 1：任何时刻绝不能向 iOS 送出刚好 3 指！
    report_hist[active]++;

    int first_btn = (cur_look_mode == LOOK_RELAY) ? 3 : 2;
    bool look_down = false, look_began = false;
    bool dummy_began = false;
    int real_keys_down = (r->f[0].flags & 1) ? 1 : 0;
    float step_move = 0.0f;

    for (int k = 0; k < IOS_FINGERS; k++) {
        bool d = (r->f[k].flags & 1) != 0;
        bool dum = d && is_dummy_pos(r->f[k].x, r->f[k].y);

        // 铁律 4：同一格按住期间，绝不能在未送 Tip=0 的情况下从垫底直接变成真按键（反之亦然）
        if (d && prev_tip[k]) {
            assert(dum == prev_is_dummy[k]);
        }

        if (k >= 1 && k < first_btn) {
            if (d) look_down = true;
            if (d && !prev_tip[k]) {
                look_began = true;
            } else if (d && prev_tip[k]) {
                float dist = hypotf((float)((int)r->f[k].x - (int)prev_look_x[k]),
                                    (float)((int)r->f[k].y - (int)prev_look_y[k]));
                total_look_travel += dist;
                if (dist > step_move) step_move = dist;
            }
            if (d) { prev_look_x[k] = r->f[k].x; prev_look_y[k] = r->f[k].y; }
        } else if (k >= first_btn && k < PAD_DUMMY) {
            if (d && !dum) real_keys_down++;
        }

        if (dum && !prev_tip[k]) dummy_began = true;

        prev_tip[k] = d;
        if (d) prev_is_dummy[k] = dum;
    }

    if (step_move > 0.0f) {
        last_report_look_step = step_move;
        last_look_move_ms = T;
    }

    if (check_camera_law && real_keys_down >= 2) {
        // 铁律 2a：三指以上战斗态中，视角指按住期间，任何垫底指绝不能新按下（0->1）抢走《和平精英》视角控制权！
        if (look_down) assert(!dummy_began);
        // 铁律 2b：视角指新按下（0->1）时，主垫底必须早已在先前报告中落定（绝不同帧竞争 NSSet 顺序）！
        if (look_began) {
            assert((r->f[PAD_DUMMY].flags & 1) != 0);
            assert(!dummy_began);
        }
    }
    return true;
}

static profile_t make_pubg_ipad_profile(int look_mode)
{
    // 对齐实机 2388x1668 iPad 横屏键位：W 移动、Q 探头、左键开火、右键开镜、空白跳跃
    profile_t p;
    memset(&p, 0, sizeof p);
    p.rotation = 1;
    p.screen_w = 2388;
    p.screen_h = 1668;
    p.joy_up = 0x1A;    // W
    p.joy_left = 0x04;  // A
    p.joy_down = 0x16;  // S
    p.joy_right = 0x07; // D
    p.joy_x = 9000;
    p.joy_y = 48000;
    p.joy_r = 9000;
    p.look_x = 32768;
    p.look_y = 12000;
    p.look_w = 26000;
    p.look_h = 42000;
    p.sens_x = 256;
    p.sens_y = 256;
    p.look_mode = (uint8_t)look_mode;
    p.node_count = 4;
    // Q = 0x14 探头、左键开火、右键开镜、空白 = 0x2C 跳跃（全部放在 x > 0.70 以和上方垫底区明确区分）
    p.nodes[0] = (profile_node_t){.type = NODE_HOLD, .code = 0x14, .x = 50000, .y = 26000};
    p.nodes[1] = (profile_node_t){.type = NODE_HOLD, .code = CODE_MOUSE_LEFT, .x = 57000, .y = 53000};
    p.nodes[2] = (profile_node_t){.type = NODE_HOLD, .code = CODE_MOUSE_RIGHT, .x = 61000, .y = 32000};
    p.nodes[3] = (profile_node_t){.type = NODE_HOLD, .code = 0x2C, .x = 62000, .y = 44000};
    return p;
}

static void init_ios_mapper(mapper_t *m)
{
    mapper_init(m);
    m->slot_limit = 6;
    m->relay_min = 20;
    m->relay_short = 30;
    m->relay_long = 45;
    m->relay_follow = true;
    m->catchup_window = 3;
    m->cursor_system = true;
}

static void step_ios_1ms(ios_look_t *il, mapper_t *m, const profile_t *p, const kmlink_state_t *in)
{
    T++;
    bool relay = (p->look_mode == LOOK_RELAY);
    ios_look_step(il, m, p, in, T, cur_retap_ms,
                  usb_ios_lift_settled(relay),
                  usb_ios_dummy_wait(T, ios_look_lead_for(cur_retap_ms)),
                  usb_ios_look_reported(relay),
                  usb_ios_pad_seq());

    float gx0 = 0.50f, gy0 = 0.01f, gx1 = 0.46f;
    float dx0, dy0, dx1, dy1;
    mapper_to_panel(p->rotation, gx0, gy0, &dx0, &dy0);
    mapper_to_panel(p->rotation, gx1, gy0, &dx1, &dy1);
    usb_set_dummy_pair(dx0, dy0, dx1, dy1, relay);

    touch_t panel[MAPPER_SLOTS];
    for (int i = 0; i < MAPPER_SLOTS; i++) {
        panel[i].down = m->touch[i].down;
        mapper_to_panel(p->rotation, m->touch[i].x, m->touch[i].y, &panel[i].x, &panel[i].y);
    }
    send_pad(panel, T, 8);
    bool pointer = m->game_mode && m->cursor_active;
    usb_send_ios_cursor(pointer, m->cursor_seq, pointer ? m->mouse_buttons : 0, m->cursor_x, m->cursor_y, T);
}

static void flush_all_up(int look_mode)
{
    cur_look_mode = look_mode;
    usb_busy_pct = 0;
    usb_block_until = 0;
    check_camera_law = false;
    touch_t zero[MAPPER_SLOTS] = {0};
    for (int i = 0; i < 60; i++) {
        T++;
        send_pad(zero, T, 8);
    }
    memset(prev_tip, 0, sizeof prev_tip);
    memset(prev_is_dummy, 0, sizeof prev_is_dummy);
}

// 测试六大实战剧本 × 三种视角模式 × 干净/忙碌 USB
static void run_combat_scenarios(int look_mode, int busy_pct, bool hard_block_on_edge)
{
    flush_all_up(look_mode);
    profile_t p = make_pubg_ipad_profile(look_mode);
    mapper_t m;
    init_ios_mapper(&m);
    ios_look_t il = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    usb_busy_pct = busy_pct;
    check_camera_law = true;

    step_ios_1ms(&il, &m, &p, &in);

    // 剧本 1：先滑视角 -> 按住 W -> 再按住 Q（使用者最常卡死的 W+Q+转视角！）+ 长距离拉枪触发多次接力/边界换手
    total_look_travel = 0;
    for (int i = 0; i < 120; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    in.keys[0] = 0x1A; // + W
    for (int i = 0; i < 120; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    if (hard_block_on_edge) usb_block_until = T + 9; // 模拟按 Q 瞬间 USB 塞住 9ms
    in.keys[1] = 0x14; // + Q（进入三指！）
    float travel_before_q = total_look_travel;
    for (int i = 0; i < 900; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    assert(total_look_travel - travel_before_q > 1500.0f);

    // 剧本 2：W+Q+持续滑视角期间，反复点按与按住左键开火（3 指 <-> 4 指来回切换，放开左键绝不卡住！）
    for (int shot = 0; shot < 4; shot++) {
        in.buttons = 1; // 按下左键（4 真指）
        for (int i = 0; i < 140; i++) { in.x += 3; in.y += 1; step_ios_1ms(&il, &m, &p, &in); }
        float before_rel = total_look_travel;
        in.buttons = 0; // 放开左键（退回 W+Q+视角 3 真指！）
        for (int i = 0; i < 140; i++) { in.x += 3; step_ios_1ms(&il, &m, &p, &in); }
        assert(total_look_travel - before_rel > 120.0f);
    }

    // 剧本 3a：W+Q 按住不放，滑鼠微停 150ms（模拟左右折返／慢速压枪），视角指绝不误抬手造成顿挫！
    for (int i = 0; i < 150; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(m.touch[1].down || (look_mode == LOOK_RELAY && m.touch[2].down));

    // 剧本 3b：滑鼠真正停手 > 310ms（LOOK_IDLE_MS）后自然抬手，双垫底维持 4 指，再次滑动立即重落！
    for (int i = 0; i < 200; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(!m.touch[1].down && (!(look_mode == LOOK_RELAY) || !m.touch[2].down));
    float before_resume = total_look_travel;
    for (int i = 0; i < 150; i++) { in.x -= 4; step_ios_1ms(&il, &m, &p, &in); }
    assert(total_look_travel - before_resume > 200.0f);

    in.keys[0] = in.keys[1] = 0;
    in.buttons = 0;
    for (int i = 0; i < 120; i++) step_ios_1ms(&il, &m, &p, &in);

    // 剧本 4：按著左键开火 + Q 探头 + 转视角（先滑再按左键+Q）
    for (int i = 0; i < 80; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    in.buttons = 1; // 左键
    for (int i = 0; i < 80; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }
    in.keys[0] = 0x14; // + Q
    float before_fq = total_look_travel;
    for (int i = 0; i < 400; i++) { in.x += 3; in.y += 2; step_ios_1ms(&il, &m, &p, &in); }
    assert(total_look_travel - before_fq > 450.0f);

    in.keys[0] = 0; in.buttons = 0;
    for (int i = 0; i < 120; i++) step_ios_1ms(&il, &m, &p, &in);

    // 剧本 5：先按住 W+Q（仅隔 2ms 极快开始滑滑鼠，以及同毫秒按下并滑动）
    in.keys[0] = 0x1A; in.keys[1] = 0x14;
    if (hard_block_on_edge) usb_block_until = T + 8;
    step_ios_1ms(&il, &m, &p, &in);
    step_ios_1ms(&il, &m, &p, &in);
    for (int i = 0; i < 250; i++) { in.x += 4; step_ios_1ms(&il, &m, &p, &in); }

    // 剧本 6：四键满载（W + Q + 左键 + 右键 + 视角）再逐一放开回三指、双指
    in.buttons = 3;
    for (int i = 0; i < 200; i++) { in.x -= 4; step_ios_1ms(&il, &m, &p, &in); }
    in.buttons = 0;
    for (int i = 0; i < 200; i++) { in.x -= 4; step_ios_1ms(&il, &m, &p, &in); }
    in.keys[0] = in.keys[1] = 0;
    for (int i = 0; i < 120; i++) step_ios_1ms(&il, &m, &p, &in);
}

// 验证三种模式（特别是单指稳定 LOOK_STEADY）在先滑再按 W+Q / 左键+Q 时：
// 从按下第 2 键到首笔 USB 视角位移报告送出 <= 28ms（旧版为 ~73ms），且首步分摊平滑、不单帧全喷
static void verify_low_latency_retap(void)
{
    for (int mode = 0; mode <= 2; mode++) {
        flush_all_up(mode);
        profile_t p = make_pubg_ipad_profile(mode);
        mapper_t m;
        init_ios_mapper(&m);
        ios_look_t il = {0};
        kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};
        check_camera_law = true;

        step_ios_1ms(&il, &m, &p, &in);
        in.keys[0] = 0x1A; // W
        for (int i = 0; i < 80; i++) { in.x += 3; step_ios_1ms(&il, &m, &p, &in); }

        uint32_t t_press_q = T + 1;
        last_look_move_ms = 0;
        last_report_look_step = 0;
        in.keys[1] = 0x14; // + Q
        uint32_t first_move_latency = 0;
        float first_step = 0;
        for (int i = 0; i < 60; i++) {
            in.x += 3;
            step_ios_1ms(&il, &m, &p, &in);
            if (!first_move_latency && last_look_move_ms >= t_press_q) {
                first_move_latency = last_look_move_ms - t_press_q;
                first_step = last_report_look_step;
            }
        }
        assert(first_move_latency > 0 && first_move_latency <= 28);
        // 28ms 总输入位移约 84px (~144 pad 单位)，首笔 8ms 报告只分摊约一半，不会单帧全数瞬移
        assert(first_step > 20.0f && first_step < 115.0f);
    }
}

// 验证自动抬手期间滑鼠位移 100% 保留（USB 实际收到的总行程与不按键单指滑动一致）
static void verify_displacement_preserved(void)
{
    flush_all_up(LOOK_STEADY);
    profile_t p = make_pubg_ipad_profile(LOOK_STEADY);
    mapper_t m1, m2;
    init_ios_mapper(&m1);
    init_ios_mapper(&m2);
    ios_look_t il1 = {0}, il2 = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    step_ios_1ms(&il1, &m1, &p, &in);
    total_look_travel = 0;
    for (int i = 0; i < 40; i++) { in.x += 2; step_ios_1ms(&il1, &m1, &p, &in); }
    for (int i = 0; i < 120; i++) {
        if (i < 60) in.x += 3;
        step_ios_1ms(&il1, &m1, &p, &in);
    }
    float travel_plain = total_look_travel;

    flush_all_up(LOOK_STEADY);
    in.x = 0;
    step_ios_1ms(&il2, &m2, &p, &in);
    in.keys[0] = 0x1A; // W
    total_look_travel = 0;
    for (int i = 0; i < 40; i++) { in.x += 2; step_ios_1ms(&il2, &m2, &p, &in); }
    in.keys[1] = 0x14; // 按下 Q 触发自动抬手，同时滑鼠继续高速滑 60ms！
    for (int i = 0; i < 120; i++) {
        if (i < 60) in.x += 3;
        step_ios_1ms(&il2, &m2, &p, &in);
    }
    float travel_retap = total_look_travel;
    assert(fabsf(travel_retap - travel_plain) <= 2.0f);
}

// 20 万次随机按键＋滑鼠＋USB 忙碌压力测试
static void verify_random_mash(void)
{
    flush_all_up(LOOK_RELAY);
    profile_t p = make_pubg_ipad_profile(LOOK_RELAY);
    mapper_t m;
    init_ios_mapper(&m);
    ios_look_t il = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    usb_busy_pct = 30;
    check_camera_law = true;
    for (int i = 0; i < 200000; i++) {
        if (rand() % 30 == 0) in.keys[0] = (rand() % 2) ? 0x1A : 0; // W
        if (rand() % 35 == 0) in.keys[1] = (rand() % 2) ? 0x14 : 0; // Q
        if (rand() % 40 == 0) in.keys[2] = (rand() % 2) ? 0x2C : 0; // Space
        if (rand() % 30 == 0) in.buttons ^= (uint8_t)(1u << (rand() % 2)); // LMB / RMB
        if (rand() % 3 != 0) {
            in.x += (int16_t)((rand() % 9) - 4);
            in.y += (int16_t)((rand() % 7) - 3);
        }
        step_ios_1ms(&il, &m, &p, &in);
    }
}

// 验证方案 B iOS 绝对座标游标：
//   1. 呼出游标（及同位置重复呼出）必先送无按键微偏唤醒包，再送自订十字座标；
//   2. 边按住 W 走位（触控板持续输出）边移动游标与左键点击不互抢、不断触；
//   3. 移动与按下左键同帧发生时，必「先送新位置（btn=0）、下一拍再按（btn=1）」；
//   4. 贴边座标自动限制在安全边距内，按住左键时收起游标必补送 btn=0 释放（含 USB 忙碌重试）。
static void verify_ios_custom_cursor(void)
{
    flush_all_up(LOOK_RELAY);
    profile_t p = make_pubg_ipad_profile(LOOK_RELAY);
    p.toggle_code = 0x35; // `~` 键
    p.cursor_x = (uint16_t)lroundf(0.75f * 65535);
    p.cursor_y = (uint16_t)lroundf(0.35f * 65535);
    p.cursor_sens = 512;  // 2.0x 游标灵敏度

    mapper_t m;
    init_ios_mapper(&m);
    m.cursor_enabled = true;
    ios_look_t il = {0};
    kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};

    usb_busy_pct = 25;
    abs_log_n = 0;

    // 先按住 W 边走位边开游标舔包
    in.keys[0] = 0x1A; // W
    for (int i = 0; i < 30; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(m.touch[0].down);

    // 第一次按 `~` 呼出游标到 (0.75, 0.35)
    in.keys[1] = 0x35;
    step_ios_1ms(&il, &m, &p, &in);
    in.keys[1] = 0;
    for (int i = 0; i < 20; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(m.cursor_active && m.touch[0].down);
    assert(abs_log_n >= 2);
    uint16_t want_x = abs_coord(p.cursor_x / 65535.0f), want_y = abs_coord(p.cursor_y / 65535.0f);
    assert(abs_log[0].buttons == 0 && abs_log[0].x != want_x && abs_log[0].y == want_y); // 微偏唤醒包
    assert(abs_log[1].buttons == 0 && abs_log[1].x == want_x && abs_log[1].y == want_y); // 精准落定十字

    // 收起游标、完全不动滑鼠，再次呼出到同一个 (0.75, 0.35)：依然必送微偏唤醒包 + 精准落定！
    in.keys[1] = 0x35; step_ios_1ms(&il, &m, &p, &in);
    in.keys[1] = 0; for (int i = 0; i < 15; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(!m.cursor_active);
    abs_log_n = 0;
    in.keys[1] = 0x35; step_ios_1ms(&il, &m, &p, &in);
    in.keys[1] = 0; for (int i = 0; i < 20; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(abs_log_n >= 2);
    assert(abs_log[0].buttons == 0 && abs_log[0].x != want_x);
    assert(abs_log[1].buttons == 0 && abs_log[1].x == want_x && abs_log[1].y == want_y);

    // 同帧大幅移动到右下边角 + 按下左键：必先送 btn=0 到新位置（且限制在安全边距内），下一包才送 btn=1！
    usb_busy_pct = 0;
    abs_log_n = 0;
    in.x += 2000;
    in.y += 2000;
    in.buttons = 1;
    for (int i = 0; i < 10; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(abs_log_n >= 2);
    uint16_t edge_max = 32767 - IOS_ABS_MARGIN;
    assert(abs_log[0].buttons == 0 && abs_log[0].x == edge_max && abs_log[0].y == edge_max);
    assert(abs_log[1].buttons == 1 && abs_log[1].x == edge_max && abs_log[1].y == edge_max);

    // 按著左键不放直接收起游标（同时模拟 USB 忙碌）：必在 USB 空出后补送 btn=0 释放！
    usb_busy_pct = 40;
    abs_log_n = 0;
    in.keys[1] = 0x35; step_ios_1ms(&il, &m, &p, &in);
    in.keys[1] = 0;
    for (int i = 0; i < 30; i++) step_ios_1ms(&il, &m, &p, &in);
    assert(!m.cursor_active && abs_log_n >= 1 && abs_log[abs_log_n - 1].buttons == 0);
    assert(m.touch[0].down); // W 走位全程不断触！
}

// 验证五个预设档位（0 关闭／12／18／28／45 ms）：
//   1. 仅这五个合法值通过 ios_look_retap_valid，预设为 18ms；
//   2. 0ms（关闭）时完全不抬起视角指（0 停顿），同时 usb.c 双垫底仍确保 0 次三指报告；
//   3. 12 / 18 / 28 / 45 ms 四档各自的首笔位移延迟严格对齐档位区间，且全部遵守防抢视角铁律。
static void verify_five_retap_gears(void)
{
    assert(IOS_LOOK_RETAP_DEFAULT == 18);
    const uint8_t gears[5] = {0, 12, 18, 28, 45};
    for (int v = 0; v < 256; v++) {
        bool expect = (v == 0 || v == 12 || v == 18 || v == 28 || v == 45);
        assert(ios_look_retap_valid((uint8_t)v) == expect);
    }

    for (int g = 0; g < 5; g++) {
        cur_retap_ms = gears[g];
        flush_all_up(LOOK_STEADY);
        profile_t p = make_pubg_ipad_profile(LOOK_STEADY);
        mapper_t m;
        init_ios_mapper(&m);
        ios_look_t il = {0};
        kmlink_state_t in = {.session = 1, .flags = KMLINK_F_KEYBOARD | KMLINK_F_MOUSE};
        check_camera_law = (cur_retap_ms > 0);

        step_ios_1ms(&il, &m, &p, &in);
        in.keys[0] = 0x1A; // W
        for (int i = 0; i < 60; i++) { in.x += 2; step_ios_1ms(&il, &m, &p, &in); }

        uint32_t t_press_q = T + 1;
        last_look_move_ms = 0;
        in.keys[1] = 0x14; // + Q
        uint32_t first_move = 0;
        bool got_move = false, ever_lifted = false;
        for (int i = 0; i < 90; i++) {
            in.x += 2;
            step_ios_1ms(&il, &m, &p, &in);
            if (!m.touch[1].down) ever_lifted = true;
            if (!got_move && last_look_move_ms >= t_press_q) {
                got_move = true;
                first_move = last_look_move_ms - t_press_q;
            }
        }
        assert(got_move);
        if (cur_retap_ms == 0) {
            assert(!ever_lifted && first_move <= 8);
        } else {
            assert(ever_lifted && first_move >= cur_retap_ms && first_move <= (uint32_t)cur_retap_ms + 11);
        }
    }
    cur_retap_ms = IOS_LOOK_RETAP_DEFAULT;
}

int main(void)
{
    srand(20261218);
    memset(report_hist, 0, sizeof report_hist);

    for (int mode = 0; mode <= 2; mode++) {
        run_combat_scenarios(mode, 0, false);
        run_combat_scenarios(mode, 25, true);
    }
    verify_low_latency_retap();
    verify_five_retap_gears();
    verify_displacement_preserved();
    verify_ios_custom_cursor();
    verify_random_mash();

    assert(report_hist[3] == 0);
    printf("iOS 防三指卡视角与低顿挫测试全部通过（各触点数报告分布：1指=%d 2指=%d 3指=%d 4指=%d 5指=%d 6指=%d 7指=%d）\n",
           report_hist[1], report_hist[2], report_hist[3], report_hist[4], report_hist[5], report_hist[6], report_hist[7]);
    return 0;
}
