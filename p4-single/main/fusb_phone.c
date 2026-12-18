// 手机接 FUSB：P4 有两组全速 USB 脚位，FUSB 接的是 PHY 0（GPIO24/25，平常给内建的 USB-Serial-JTAG 用，2026-12-11 实测
// FUSB 接电脑出现的就是它），USB-OTG 1.1（TinyUSB）预设在 PHY 1（GPIO26/27，这块板没接 Type-C）。
// 所以启动 TinyUSB 前要对调，否则手机完全没反应。对调后 FUSB 不再是序列埠；烧录要先还回去，见下面的 p4_fusb_to_rom。
#include "driver/gpio.h"
#include "hal/usb_serial_jtag_ll.h"
#include "hal/usb_wrap_ll.h"
#include "esp_rom_sys.h"
#include "soc/lp_system_reg.h"
#include "soc/soc.h"

void p4_fusb_to_phone(void)
{
    gpio_set_drive_capability(GPIO_NUM_24, GPIO_DRIVE_CAP_3);      // usb_phy 只会设 GPIO26/27
    gpio_set_drive_capability(GPIO_NUM_25, GPIO_DRIVE_CAP_3);
    usb_wrap_ll_phy_select(&USB_WRAP, 0);
}

// 手机 APP 要烧录：把 FUSB 还给内建的 USB-Serial-JTAG，重新开机进 ROM 下载模式（303A:1001），同一条线就能烧。
// 呼叫前要先 usb_disconnect 并等手机看到拔除。作法同 arduino-esp32 的 usb_persist_restart（P4）：
// 脚位对调记在 LP_SYS，重设后还在，所以一定要先换回来；要整个系统重设，只重设 CPU（esp_restart）时 ROM 不会重新初始化 USB。
// 旗标由 APP 烧完后清掉（EspRom.watchdogReset），拔掉电源也会没有。
void p4_fusb_to_rom(void)
{
    usb_serial_jtag_ll_phy_select(0);
    usb_serial_jtag_ll_phy_enable_pad(true);
    REG_SET_BIT(LP_SYSTEM_REG_SYS_CTRL_REG, LP_SYSTEM_REG_FORCE_DOWNLOAD_BOOT);
    esp_rom_software_reset_system();
    while (true) { }
}
