// 解析鼠标的 HID 报告描述符，支持 Report ID、16 位位移和侧键。纯 C，可在电脑上测试。
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint16_t bit; uint8_t size; } hid_field_t;   // size = 0 表示没有

typedef struct {
    uint8_t report_id;            // 0 = 报告不带 ID
    hid_field_t buttons;          // size = 按键数
    hid_field_t x, y, wheel;
} mouse_layout_t;

typedef struct {
    uint8_t buttons;
    int32_t dx, dy, wheel;
} mouse_report_t;

// 找出第一个含相对 X/Y 的鼠标报告
bool mouse_parse_descriptor(const uint8_t *desc, size_t len, mouse_layout_t *out);
// 报告不属于此布局（ID 不同或太短）时回传 false
bool mouse_decode(const mouse_layout_t *m, const uint8_t *data, size_t len, mouse_report_t *out);
