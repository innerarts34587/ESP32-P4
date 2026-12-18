// 键鼠 -> 触点。算法参考 QtScrcpyCore 的 inputconvertgame（Apache-2.0）：
// 摇杆渐进推出、视角到边界后抬起并回到中心、停止移动一段时间后抬起。纯 C，可在电脑上测试。
#pragma once
#include "kmlink.h"
#include "profile.h"
#include "hand.h"

#define MAPPER_SLOTS 8             // 0 摇杆，1 视角，2..7 按键（双指接力时 2 也给视角）

typedef struct { bool down; float x, y; } touch_t;      // 游戏方向比例 0..1

typedef struct {
    touch_t touch[MAPPER_SLOTS];
    bool game_mode;                // false = 不输出触控（没有键位、编辑中）；位移和滚轮累积在 mouse_*，由呼叫端取用后清零
    int32_t mouse_dx, mouse_dy, mouse_wheel;
    uint8_t mouse_buttons;

    bool cursor_enabled;           // 悬浮窗在线，才能显示游标
    bool cursor_on;                // 切换键按出来的游标（悬浮窗短暂失联时保留，恢复后再显示）
    bool cursor_fresh;             // 下次出现时回到设定的位置（只有按切换键叫出来时）
    bool cursor_active, suppress_left, cursor_gap, left_prev, menu_active;
    float cursor_x, cursor_y, cursor_dx, cursor_dy;
    uint32_t cursor_change_ms, cursor_press_ms, cursor_seq;

    // 以下为内部状态
    bool has_base, toggle_prev;
    // 背包键目前是不是打开的（每个节点一位）。mapper_release 不清：键鼠短暂断线后下一下仍是关闭；换键位时呼叫端清零
    uint64_t bag_open;
    // 关闭背包后的视角手指：0 平常，1 等背包画面收掉（先不按下），2 已按下、等著重按一次，3 正在重按
    uint8_t bag_look;
    uint32_t bag_close_ms;
    bool sprint_latched, shift_prev;   // 切换奔跑：按一下 Shift 锁定奔跑，再按一下才取消
    uint8_t session;
    uint16_t base_x, base_y, base_wheel;
    uint32_t offset_seed;
    // 按键手指刚放开的时间：歇一下才重用，手机才看得到抬起（见 mapper.c 的 alloc_slot）。每位一槽
    uint8_t slot_down, slot_rest;
    uint32_t slot_lift_ms[MAPPER_SLOTS];
    uint8_t slot_limit;            // 按键最多用到第几槽（不含），预设 MAPPER_SLOTS；iOS 触控板 7 指、留一格垫底，设成 6
    // 双指接力的交接时间（毫秒）：新指按下后至少等 relay_min 才放开旧指，平常重叠 relay_short..relay_long（随机）。
    // 预设照 Android 调；iOS 的触控经缩放转换，新指的按下晚一点才到游戏，要重叠久一点
    uint8_t relay_min, relay_short, relay_long;
    // 接力重叠期间新指也跟著动（按下停 LOOK_SETTLE_MS 后和旧指同步位移）：游戏若改跟最新按下的手指，
    // 重叠期间转动也不会停。2026-12-10 iOS 实测接力本身没有空档，但新指要原地停 38–46 ms，推测是黏手的原因
    bool relay_follow;
    // 视角手指按下（起步、换手）后，累积的位移分几步补完（每步约 1 ms）。预设 12；iOS 用 3（2026-12-10 实测起步较跟手）
    uint8_t catchup_window;
    bool relay_moving;                     // relay_follow：新指已经开始跟动
    float relay_ax, relay_ay;              // relay_follow：接力开始时旧指的位置（新指第一次跟动时补上旧指这段走过的距离）
    // 游标用手机系统的指标（iOS：AssistiveTouch 的圆形指标）：游标期间不出触点，
    // 鼠标位移和左键改放进 mouse_dx/dy、mouse_buttons，由呼叫端当普通滑鼠送出
    bool cursor_system;
    // 轮盘手势模型（APP 采样页录的）；NULL 或没有推出轨迹时照旧用内建的弧线和微动。换模型后要呼叫 mapper_release
    const hand_t *hand;
    int8_t joy_ta, joy_tb;                 // 这段移动混合的两条轨迹，-1 = 这段不用模型
    float joy_tw, joy_tside;               // 混合比例、侧向的正负
    float joy_reach;                       // 这次推出的距离（轮盘半径为 1；照手势模型可能推到圈外），转向时保持
    float joy_hx, joy_hy;                  // 按住时停的位置（微动绕著它）
    bool joy_arc;                          // 这段沿圆弧走（转向）：角度和半径一起内插，不切过轮盘里面
    bool joy_sprint;                       // 目前的目标是奔跑钮：放开时要先拉回中心，避免游戏锁定自动奔跑
    float joy_px, joy_py, joy_dx, joy_dy;
    float joy_cx, joy_cy;                  // 这次按下的轮盘中心（比例）；有随机框时每次按下重新取
    float joy_tx, joy_ty, joy_fx, joy_fy, joy_gx, joy_gy, joy_bow;   // 目标方向、本段移动的起点、终点和弧度
    uint32_t joy_seg_ms, joy_seg_len, joy_push_end;
    float look_px, look_py, carry_x, carry_y;
    float look_vx, look_vy;                // 近期移动方向（约 50ms 平均）
    float look_fx, look_fy;                // 反应较快的速度（约 8ms），用来算接力提前量
    uint32_t look_last_ms, look_lift_ms, look_press_ms, relay_ms;
    uint8_t relay_hold;             // 这次接力要重叠多久（ms），每次随机
    bool look_lifting, look_rejoin, relay;
    uint8_t catchup_steps;                 // 剩余几步补完换手期间累积的位移
    uint8_t look_slot;                     // 目前负责视角的手指
    // mx/my：多功能键被鼠标拖动的距离（像素）。phase/key_ms/gap_ms：有触发旗标的按键（见 step_flagged）
    struct { bool pressed, latched; int8_t slot; uint8_t phase, taps; uint32_t start_ms, key_ms, gap_ms; float dx, dy, mx, my; } node[PROFILE_MAX_NODES];
} mapper_t;

void mapper_init(mapper_t *m);
// 松开全部手指（断线、换设定、进入编辑时呼叫）。不改变游戏/鼠标模式。
void mapper_release(mapper_t *m);
// 约每 1ms 呼叫一次
void mapper_step(mapper_t *m, const profile_t *p, const kmlink_state_t *in, uint32_t now_ms);

// 某个代码目前是否按下（滚轮除外）
bool mapper_code_down(const kmlink_state_t *in, uint8_t code);
// 游戏方向 -> 手机直屏方向（Android 触控屏座标固定为直屏）
void mapper_to_panel(uint8_t rotation, float x, float y, float *px, float *py);

// 手机接外接显示器（HDMI）镜像时，Android 把 USB 触控萤幕改对应到那台显示器，画面在里面等比例置中、有黑边。
// 游戏画面 (0..1) 先缩放位移到显示器上的内容范围，再依显示器方向旋转。没接显示器时是整面 (0, 0, 1, 1)。
typedef struct { uint8_t rotation; float x, y, w, h; } panel_map_t;
#define PANEL_MAP_LEN 9
// 内容：方向、x、y、w、h（各 int16 小端，1/16384）。不合法时回传 false，*m 不变
bool panel_map_parse(const uint8_t *d, uint16_t len, panel_map_t *m);
void panel_map_apply(const panel_map_t *m, float x, float y, float *px, float *py);
