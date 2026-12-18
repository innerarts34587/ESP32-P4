// USB Host 读取键鼠（可经 Hub），整理成 kmlink_state_t。
// S3-A 用它经 UART 送给 S3-B；P4 单板直接交给同一颗晶片上的映射。
#pragma once
#include <stdint.h>
#include "kmlink.h"

// 安装 USB Host 和 HID 驱动，之后在背景处理插拔。
// peripheral_map：0 = 预设控制器（S3 只有一个；P4 是高速口）；P4 的 BIT0 = 高速口、BIT1 = 全速口。
// core：USB 任务跑在哪个核心。on_change：有新报告、插拔或出错时呼叫（在 HID 驱动的任务里，要很快返回）。
void kminput_start(unsigned peripheral_map, int core, void (*on_change)(void));

// 认不到键鼠时会自动重新连接 USB 口；驱动整个卡住时只能重新开机，这里换成自己的做法（P4 重开会让手机断一下，
// 还要留在原本的模式）。NULL = 直接 esp_restart()。过流脚低电位 = 过流，-1 = 这块板没有。都要在 kminput_start 之前呼叫。
void kminput_on_restart(void (*restart)(void), int max_restarts);
void kminput_overcurrent_pin(int gpio);

// 目前状态：修饰键、按键、滑鼠键、累加位移、flags（键盘／滑鼠已连接、传输错误次数）、diag（没认到键鼠的原因）。不填 session、seq。
void kminput_snapshot(kmlink_state_t *s);

// 诊断：收到的滑鼠报告总数（算回报率用）
uint32_t kminput_mouse_reports(void);
