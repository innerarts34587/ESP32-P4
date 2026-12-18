// S3-B 的 Wi-Fi 热点和网页版键位编辑（http://192.168.4.1/CHY.html）。按 BOOT 开关热点，灯亮蓝色表示开著
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mapper.h"

void web_start(void);
void web_key_event(uint8_t code, bool down);    // 编辑中按下的键，给网页绑定用；可从其他任务呼叫

// 由 main.c 实作
void app_touches(touch_t out[MAPPER_SLOTS]);
