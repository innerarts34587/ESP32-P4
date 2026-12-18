#include "profile.h"
#include <math.h>

static uint16_t u16(const uint8_t *p) { return p[0] | (p[1] << 8); }

// [0]'K' [1]'M' [2]版本 [3]rotation [4]toggle [5]node_count [6..7]w [8..9]h [10..13]上左下右
// [14]joy_x [16]joy_y [18]joy_r [20]look_x [22]look_y [24]look_w [26]look_h [28]sens_x [30]sens_y
// [32]look_mode（未知值当 0） [33]非 0 = 关闭奔跑（APP 1.4 写过） [34..35]奔跑距离百分比，0 = 不用
// 版本 2 加上 [36]游标 x [38]游标 y [40]斜跑角度（度，0..80） [41]触控回报间隔（毫秒，0 = 不限；旧版写 0） [42..43]保留
//   [42] bit0 = 游标按住才显示（2026-12-11 起；旧韧体当保留位忽略，照旧按一下切换）
//        bit1 = 按一下 Shift 切换奔跑（2026-12-11 起；旧韧体忽略，照旧按住 Shift）
//        bit2..7 = 游戏游标灵敏度 v（2026-12-12 起；旧韧体忽略，照旧 1 倍）：0 = 1 倍，1..63 = 2^((v-32)/16) 倍（约 0.26～3.8）
// 版本 3 加上 [43]步骤数（预留给步骤序列，目前必须为 0）
//   [44]轮盘随机框 x [46]y [48]w（0 = 不随机） [50]h
// 之后每个节点：版本 1、2 为 10 byte：type code x y x2 y2（背包键 NODE_BAG：x y = 打开的位置，x2 y2 = 关闭的位置）
//   版本 3 为 18 byte，再加 [10]触发旗标 NF_* [11]落点半径（0 = 预设） [12]hold_ms [14]repeat_ms
//   [16]步骤起点 [17]步骤数（预留，目前必须为 0）
// APP 和网页只有用到版本 3 的功能时才写版本 3，否则照旧写版本 2
bool profile_parse(const uint8_t *d, size_t len, profile_t *out)
{
    if (len < PROFILE_HEADER_V1 || d[0] != 'K' || d[1] != 'M' || d[2] < 1 || d[2] > PROFILE_VERSION) return false;
    uint8_t ver = d[2];
    size_t head = ver == 1 ? PROFILE_HEADER_V1 : ver == 2 ? PROFILE_HEADER_V2 : PROFILE_HEADER_LEN;
    size_t node_len = ver >= 3 ? PROFILE_NODE_LEN : PROFILE_NODE_V2;
    uint8_t n = d[5];
    if (len < head || d[3] > 3 || n > PROFILE_MAX_NODES || len != head + (size_t)n * node_len) return false;
    if (u16(&d[6]) == 0 || u16(&d[8]) == 0) return false;
    if (ver >= 3 && d[43] != 0) return false;                    // 这一版还不会执行步骤序列
    for (int i = 0; i < n; i++) {
        const uint8_t *p = &d[head + i * node_len];
        if (p[0] < NODE_HOLD || p[0] > (ver >= 2 ? NODE_BAG : NODE_SWIPE)) return false;
        if (ver >= 3 && p[17] != 0) return false;
    }

    *out = (profile_t){
        .rotation = d[3], .toggle_code = d[4], .node_count = n, .cursor_hold = ver >= 2 && (d[42] & 1), .sprint_toggle = ver >= 2 && (d[42] & 2),
        .cursor_sens = ver >= 2 && d[42] >> 2 ? (uint16_t)lroundf(256 * exp2f(((d[42] >> 2) - 32) / 16.f)) : 256,
        .screen_w = u16(&d[6]), .screen_h = u16(&d[8]),
        .joy_up = d[10], .joy_left = d[11], .joy_down = d[12], .joy_right = d[13],
        .joy_x = u16(&d[14]), .joy_y = u16(&d[16]), .joy_r = u16(&d[18]),
        .sprint_percent = !d[33] && u16(&d[34]) >= 110 && u16(&d[34]) <= 800 ? u16(&d[34]) : 0,
        .look_x = u16(&d[20]), .look_y = u16(&d[22]), .look_w = u16(&d[24]), .look_h = u16(&d[26]),
        .sens_x = u16(&d[28]), .sens_y = u16(&d[30]), .look_mode = d[32] <= LOOK_STEADY ? d[32] : LOOK_SINGLE,
        .cursor_x = ver >= 2 ? u16(&d[36]) : 32768, .cursor_y = ver >= 2 ? u16(&d[38]) : 32768,
        .sprint_angle = ver < 2 ? SPRINT_ANGLE_DEFAULT : d[40] <= 80 ? d[40] : 80,
        .touch_ms = ver >= 2 && d[41] <= PROFILE_TOUCH_MS_MAX ? d[41] : 0,
    };
    if (ver >= 3) {
        out->joy_range_x = u16(&d[44]); out->joy_range_y = u16(&d[46]);
        out->joy_range_w = u16(&d[48]); out->joy_range_h = u16(&d[50]);
        if (!out->joy_range_h) out->joy_range_w = 0;
    }
    for (int i = 0; i < n; i++) {
        const uint8_t *p = &d[head + i * node_len];
        profile_node_t *k = &out->nodes[i];
        *k = (profile_node_t){p[0], p[1], u16(p + 2), u16(p + 4), u16(p + 6), u16(p + 8), .radius = PROFILE_RADIUS_DEFAULT};
        if (ver >= 3) {
            k->flags = p[10] & (NF_MASK | NF_STOP_RUN);
            if (p[11]) k->radius = p[11];
            k->hold_ms = u16(p + 12);
            k->repeat_ms = u16(p + 14);
        }
    }
    return true;
}
