// 不支援 Boot 协议的键盘（部分电竞键盘、无线接收器）：从报告描述符找出按键在哪里。6 键阵列和全键无冲的位元图都认得。
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KBD_FIELDS 12

typedef struct {
    uint16_t bit;           // 在报告里的位置（不含 Report ID）
    uint8_t id, count;
    int16_t usage;          // 位元图：第一个位元的按键码；阵列：加到数值上的偏移
    bool array;             // true = 每 8 位元是一个按键码
} kbd_field_t;

typedef struct { kbd_field_t f[KBD_FIELDS]; uint8_t n; bool has_id; } kbd_layout_t;

bool kbd_parse_descriptor(const uint8_t *d, size_t len, kbd_layout_t *out);     // 回传是不是真的键盘（有字母键）
// 报告里没有的部分（修饰键或按键在另一个 Report ID）保持原样。回传这份报告是不是键盘的
bool kbd_decode(const kbd_layout_t *m, const uint8_t *d, size_t len, uint8_t *mods, uint8_t keys[6]);
