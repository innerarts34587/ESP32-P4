// 每个 HID 介面要怎么读：用 Boot 格式还是照报告描述符，键盘、鼠标各算不算。纯 C，可在电脑上测试。
//
// 无线接收器常见的三种写法（2026-12-15 用户反馈很多无线键鼠用不了）：
// 1. 键鼠套装：介面 0 是 Boot 键盘，鼠标在另一个非 Boot 介面（和媒体键、电源键混在一起，带 Report ID）
// 2. 键盘和鼠标在同一个介面，用 Report ID 分开：切成 Boot 协议后按规范只剩键盘，鼠标就没了
// 3. 宣称支援 Boot，却不理会切换、照样送带 Report ID 的报告：照 8 byte 读会把 ID 当成修饰键
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "kbd_parser.h"
#include "mouse_parser.h"

typedef struct {
    bool kbd, mouse;          // 这个介面提供的
    bool fixed;               // 键盘照 Boot 的 8 byte 格式读
    bool parsed;              // keymap 可用（fixed 时当备用：收到的不是 8 byte 就改照描述符读）
    kbd_layout_t keymap;
    mouse_layout_t layout;
} hid_iface_t;

typedef struct {
    uint8_t mods, keys[6], buttons;
    int32_t dx, dy, wheel;
} hid_state_t;

// Boot 键盘介面。回传 true = 要切成 Boot 协议；false = 维持报告协议（照描述符读）
bool hid_iface_boot_keyboard(hid_iface_t *f, const uint8_t *desc, size_t len);
// Boot 鼠标介面。回传 true = 要切成 Boot 协议（看不懂描述符时）
bool hid_iface_boot_mouse(hid_iface_t *f, const uint8_t *desc, size_t len);
// 非 Boot 介面：have_kbd / have_mouse = 目前已经能用的（所有设备合计），已经有的那一种不再占用 USB 通道。
// 回传这个介面要不要开著
bool hid_iface_other(hid_iface_t *f, const uint8_t *desc, size_t len, bool have_kbd, bool have_mouse);
// 收到一份报告：更新 s 的按键，鼠标位移「加」进 s。回传是不是鼠标报告
bool hid_iface_input(const hid_iface_t *f, const uint8_t *d, size_t len, hid_state_t *s);
