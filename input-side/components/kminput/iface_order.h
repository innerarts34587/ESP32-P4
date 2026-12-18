// 先开哪个键鼠介面。S3 只有 8 个 USB 通道，开错了真正的鼠标就没有位子。
// 很多电竞键盘自带一个「鼠标介面」（鼠标也常自带键盘介面），从不送资料。以前一报到就开，并且当成鼠标已经接上：
// 真正的鼠标如果不是标准 Boot 介面就不会再去开，通道不够时也是它被挤掉，而且状态还显示正常（2026-12-17）。
// 纯函式，tests/test_host.c 在电脑上测。
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t addr;
    bool used;          // 这一格有东西
    bool boot;          // 标准的 Boot 键盘或鼠标介面
    bool first;         // 这个设备的第一个标准介面。是什么设备，看第一个最准
    bool seen;          // 真的送过资料
    bool kbd, mouse;    // 哪一种（等著开的非标准介面还不知道，都是 false）
    bool real_kbd, real_mouse;   // 确定是真的：设备的主介面，或者送过资料
} iface_info_t;

// 等著开的 w[i] 排第几，越小越先；-1 = 不用开了。o 是已经开著的
//   0 设备的主介面（标准键盘、鼠标）  1 整个设备都没有标准介面，要看报告描述符
//   2 同一个设备的第二个标准介面（接收器的鼠标，或键盘自带的假鼠标）  3 有标准介面的设备的其他介面，还缺才看
int iface_rank(const iface_info_t *w, int n, int i, const iface_info_t *o, int m);

// 看 w 这个设备的报告描述符时，哪一种已经有了、不用再找
void iface_have(const iface_info_t *w, const iface_info_t *o, int m, bool *kbd, bool *mouse);

// 通道不够、w 打不开时，关掉哪一个开著的介面让位；-1 = 没有能关的。送过资料的一定不关
//   主介面要位子：关掉任何一个附带的
//   附带介面要位子，而且那一种还没有真的：别的设备的键盘已经用过，就关掉同一个设备没用过的键盘（有线键盘＋无线接收器的鼠标）
int iface_victim(const iface_info_t *w, int rank, const iface_info_t *o, int m);
