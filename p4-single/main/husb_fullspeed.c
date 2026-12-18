// HUSB（高速主机口）锁在全速。供电扩展坞是高速集线器，键鼠是全速／低速设备，两者之间要靠集线器的
// 交易转换（split transaction），ESP-IDF 5.5 的主机驱动不支援：usb/hub.c 看到「高速集线器下面接非高速设备」
// 直接报错、不建立设备。主机只讲全速时，集线器会改用全速连上来，下面的键鼠就和接在 S3-A 一样。
// 滑鼠 1000 次/秒在全速下够用。
// 这个位元在控制器重设后会清掉，而驱动在安装和出错复原时都会重设，所以包住这两个函式，每次重设后再设一次。
// 重设后控制器要约 25 ms 才切到主机模式，在那之前写 HCFG 会被忽略（2026-12-12 实测），所以要先等它切好。
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "hal/usb_dwc_hal.h"
#include "hal/usb_dwc_ll.h"

void __real_usb_dwc_hal_init(usb_dwc_hal_context_t *hal, int port_id);
void __real_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t *hal);

static bool lock_full_speed(usb_dwc_hal_context_t *hal)
{
    for (int i = 0; i < 600 && !hal->dev->gintsts_reg.curmod; i++) esp_rom_delay_us(100);
    usb_dwc_ll_hcfg_set_fsls_supp_only(hal->dev);
    return hal->dev->hcfg_reg.fslssupp;
}

void __wrap_usb_dwc_hal_init(usb_dwc_hal_context_t *hal, int port_id)
{
    __real_usb_dwc_hal_init(hal, port_id);
    if (lock_full_speed(hal)) ESP_EARLY_LOGI("husb", "USB 主机锁在全速（扩展坞也用全速连）");
    else ESP_EARLY_LOGE("husb", "锁定全速失败");
}

void __wrap_usb_dwc_hal_core_soft_reset(usb_dwc_hal_context_t *hal)
{
    __real_usb_dwc_hal_core_soft_reset(hal);
    lock_full_speed(hal);
}
