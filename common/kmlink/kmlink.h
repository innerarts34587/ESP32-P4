// S3-A（读键鼠）-> S3-B（触控）的 UART 协议，两块板共用。
//
// 每一帧都是「完整状态」，不是增量事件：
//   - 鼠标位移送的是累加值，接收端自己相减，丢一帧不会丢位移
//   - 没有变化时也每 KMLINK_KEEPALIVE_MS 送一次，接收端可侦测断线并松开所有按键
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KMLINK_BAUD          2000000
#define KMLINK_KEEPALIVE_MS  10
#define KMLINK_TIMEOUT_MS    50      // 接收端超过这个时间没收到有效帧 = 断线
#define KMLINK_FRAME_LEN     22

typedef struct {
    uint8_t session;    // 发送端每次开机随机；改变时接收端要重设位移基准
    uint8_t seq;
    uint8_t mods;       // HID 修饰键（bit0 左Ctrl, bit1 左Shift, bit2 左Alt ...）
    uint8_t keys[6];    // HID usage，0 = 空
    uint8_t buttons;    // bit0 左 bit1 右 bit2 中 bit3 后退 bit4 前进
    uint16_t x, y;      // 位移累加值（溢位回绕）
    uint16_t wheel;     // 滚轮累加值
    uint8_t flags;      // KMLINK_F_*
    uint8_t diag;       // KMLINK_D_*：S3-A 的 USB 口现在怎么了（2026-12-15 起；旧版 S3-A、电脑程式为 0）
} kmlink_state_t;

#define KMLINK_F_KEYBOARD  0x01      // 键盘已连接
#define KMLINK_F_MOUSE     0x02      // 鼠标已连接
#define KMLINK_F_ERR_SHIFT 2         // 高 6 位：S3-A 的 USB 传输错误次数（回绕计数，诊断用；旧版 S3-A 为 0）

// 没侦测到键盘或鼠标的原因。S3-B 原样交给 APP（PING 回复）和网页，两边的文字要一起改
enum {
    KMLINK_D_UNKNOWN,       // 旧版 S3-A，不会说
    KMLINK_D_NONE,          // USB 口上什么都没有：没插、没有电、转接头不通
    KMLINK_D_TRYING,        // 正在认
    KMLINK_D_FAILED,        // 有设备但识别失败，会一直自动重试
    KMLINK_D_HUB_ONLY,      // 只认到 Hub
    KMLINK_D_NOT_HID,       // 认到设备，但不是键盘或鼠标
    KMLINK_D_FULL,          // USB 通道用完
    KMLINK_D_OVERCURRENT,   // 过流（一体板）
    KMLINK_D_OK,
};

void kmlink_encode(const kmlink_state_t *s, uint8_t out[KMLINK_FRAME_LEN]);

typedef struct {
    uint8_t buf[KMLINK_FRAME_LEN];
    uint8_t len;
    uint32_t crc_errors;
} kmlink_rx_t;

// 逐 byte 喂入；组成一个有效帧时回传 true 并填入 *s
bool kmlink_feed(kmlink_rx_t *rx, uint8_t byte, kmlink_state_t *s);
