// 上板测试版（KM_NO_PHONE）：FUSB 留给电脑看日志，没有网页。
#include "web.h"

void web_start(void) {}
void web_key_event(uint8_t code, bool down) { (void)code; (void)down; }
