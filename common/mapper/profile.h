// 键位设定。APP 产生这个二进位格式，经 USB 写入 S3-B 并存进 Flash。
// 所有座标都是「游戏画面方向」的比例：0 = 左/上，65535 = 右/下。多 byte 栏位为小端序。
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROFILE_VERSION    3         // 1 = APP 1.9.4 以前；2 = APP 2.1 以前。旧版本仍可读
#define PROFILE_MAX_NODES  40
#define PROFILE_HEADER_V1  36
#define PROFILE_HEADER_V2  44
#define PROFILE_HEADER_LEN 52
#define SPRINT_ANGLE_DEFAULT 45      // 版本 1 没有这一项
#define PROFILE_NODE_V2    10        // 版本 1、2 的节点长度
#define PROFILE_NODE_LEN   18
#define PROFILE_MAX_LEN    (PROFILE_HEADER_LEN + PROFILE_MAX_NODES * PROFILE_NODE_LEN)
#define PROFILE_RADIUS_DEFAULT 5     // 按键落点随机半径（设定画面像素），节点写 0 时用这个

// 按键代码：0x04..0xE7 = HID 键盘 usage（0xE0..0xE7 为左右 Ctrl/Shift/Alt/Win）
enum {
    CODE_NONE = 0,
    CODE_MOUSE_LEFT = 0xF0, CODE_MOUSE_RIGHT, CODE_MOUSE_MIDDLE, CODE_MOUSE_BACK, CODE_MOUSE_FORWARD,
    CODE_WHEEL_UP = 0xF5, CODE_WHEEL_DOWN = 0xF6,
};

enum {
    NODE_HOLD = 1,      // 按住 = 手指按住
    NODE_TOGGLE = 2,    // 按一下按住，再按一下松开（例如把「长按开镜」变成切换）
    NODE_SWIPE = 3,     // 按下时从 (x,y) 滑到 (x2,y2)
    NODE_MENU = 4,      // 多功能：短按 = 点击；长按后鼠标在 (x,y) 为中心的圆内拖动手指，放开选取（像 GTA 武器轮盘）
                        // x2 = 圆的半径（相对萤幕高度），y2 = 鼠标灵敏度（256 = 1 像素／计数）
    NODE_BAG = 5,       // 背包：第一次按下点 (x,y) 打开，再按一下点 (x2,y2) 关闭，轮流（2026-12-11 起；旧韧体不认，整份键位会被拒绝）
};

#define PROFILE_TOUCH_MS_MAX 20

// 节点触发方式（版本 3），只对 NODE_HOLD 的一般按键有效，滚轮和其他类型忽略
enum {
    NF_TAP_PRESS   = 1,     // 按下先点一下，再按住
    NF_TAP_RELEASE = 2,     // 按住时不动作，放开才点一下；和其他旗标同时设定时以这个为准
    NF_REPEAT      = 4,     // 按住期间连点，间隔 repeat_ms
    NF_HOLD_FIRST  = 8,     // 按住 hold_ms 之后才开始动作，提早放开就什么都不做
    NF_MASK        = 15,    // 以上是触发方式
    NF_STOP_RUN    = 16,    // 任何类型都能用：手指按下时取消「按一下 Shift 切换」的奔跑（蹲、趴、开镜会让游戏停跑，2026-12-14 起；旧韧体忽略）
    NF_BAG_HOLD    = 1,     // 只对背包键：按住打开背包、放开关闭（不设 = 按一下切换）。和 NF_TAP_PRESS 同一位，依节点类型解读
};

// 视角手指到达区域边缘时怎么换手
enum {
    LOOK_SINGLE = 0,    // 单指：抬起、在另一侧重新按下
    LOOK_RELAY = 1,     // 双指接力：第二根手指先按下，再抬起第一根；部分游戏不支援
    LOOK_STEADY = 2,    // 单指，抬起和按下各停一帧以上，给会漏掉快速抬按的游戏用
};

typedef struct {
    uint8_t type, code;
    uint16_t x, y, x2, y2;
    uint8_t flags;                 // NF_*，版本 2 以前为 0
    uint8_t radius;                // 落点随机半径（设定画面像素）
    uint16_t hold_ms, repeat_ms;
} profile_node_t;

typedef struct {
    uint8_t rotation;              // Android Surface.ROTATION_*：0/1/2/3
    uint8_t toggle_code;           // 按一下显示游戏游标，再按一下隐藏（cursor_hold 时改成按住显示、放开隐藏）
    bool cursor_hold;              // 呼出游标的方式：false = 按一下切换，true = 按住显示、放开隐藏
    uint16_t cursor_sens;          // 游戏游标灵敏度，256 = 鼠标 1 格走 1 个萤幕像素；0 也当 256
    uint16_t screen_w, screen_h;   // 游戏方向的像素尺寸，用来保持比例
    uint8_t joy_up, joy_left, joy_down, joy_right;   // 全为 0 = 不用摇杆
    uint16_t joy_x, joy_y, joy_r;  // joy_r：相对萤幕高度
    uint16_t joy_range_x, joy_range_y, joy_range_w, joy_range_h;   // 每次按下时轮盘中心在这个框内随机（浮动轮盘用）；w = 0 = 固定在 joy_x/joy_y
    uint16_t sprint_percent;       // 奔跑钮在轮盘正上方多远，占轮盘半径的百分比；0 = 不用
    uint16_t look_x, look_y, look_w, look_h;         // 视角区域左上角和大小；w = 0 = 不用
    uint16_t sens_x, sens_y;       // 每个鼠标计数移动多少像素，256 = 1 像素
    uint8_t look_mode;             // LOOK_*
    uint16_t cursor_x, cursor_y;   // 游标每次出现的位置
    uint8_t sprint_angle;          // 奔跑时按左右键，触点绕轮盘中心偏转的角度（度）
    bool sprint_toggle;            // 奔跑方式：false = 按住 Shift 奔跑，true = 按一下 Shift 切换（再按一下才取消）
    uint8_t touch_ms;              // 触控回报最短间隔（毫秒），0 = 每毫秒；手指按下或抬起一律立刻送
    uint8_t node_count;
    profile_node_t nodes[PROFILE_MAX_NODES];
} profile_t;

// 格式不合法时回传 false，*out 不会被修改
bool profile_parse(const uint8_t *data, size_t len, profile_t *out);
