// P4 单板的「调键位模式」：P4 没有 Wi-Fi，改成从 FUSB 变成一张 USB 有线网卡（CDC-NCM，iOS／macOS／Windows／Linux 内建支援），
// 手机打开 http://192.168.4.1/CHY.html 调键位。这时不是触控装置；按 BOOT 或网页的「完成」重新开机，变回触控装置。
#pragma once
#include <stdbool.h>

bool p4_net_mode(void);                     // 这次开机是不是调键位模式（第一次呼叫时决定，之后不变）
void p4_net_reboot(bool net);               // 重新开机，net = 进调键位模式；否则回游戏
bool p4_net_start(void);                    // 网卡、IP 和 DHCP；成功后就能开网页伺服器
bool p4_net_linked(void);                   // 手机已经认到网卡
