// S3-A：USB Host 读取键鼠（可经 Hub，components/kminput），把状态经 UART 送给 S3-B。
//
// 接线：A GPIO17(TX) -> B GPIO18(RX)，A GPIO18(RX) <- B GPIO17(TX)，GND 相连
#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "soc/usb_dwc_struct.h"
#include "kminput.h"
#include "kmlink.h"

static const char *TAG = "input";

#define LINK_UART   UART_NUM_1
#define LINK_TX     17
#define LINK_RX     18
#define KB_FLG      4            // 一体板：键鼠口限流开关的过流旗标，低电位 = 过流（开发板上没接，内部上拉读到高）

static TaskHandle_t sender;

static void notify_sender(void) { xTaskNotifyGive(sender); }


static void sender_task(void *arg)
{
    kmlink_state_t s = {.session = (uint8_t)esp_random()};
    uint8_t frame[KMLINK_FRAME_LEN];
    while (true) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(KMLINK_KEEPALIVE_MS));   // 有新报告立刻送，否则送保活
        kminput_snapshot(&s);
        s.seq++;
        kmlink_encode(&s, frame);
        uart_write_bytes(LINK_UART, frame, sizeof frame);
    }
}

// 诊断：USB 根端口状态改变时输出，用来区分「没供电／数据线没通」和「枚举失败」
static void log_port(void)
{
    static uint32_t prev = UINT32_MAX;
    const usb_dwc_hprt_reg_t r = {.val = USB_DWC.hprt_reg.val};
    uint32_t key = r.prtpwr << 4 | r.prtconnsts << 3 | r.prtena << 2 | r.prtlnsts;
    if (key == prev) return;
    prev = key;
    ESP_LOGI(TAG, "USB端口：供电位=%d 已连接=%d 已启用=%d D+=%d D-=%d 速率=%d", (int)r.prtpwr, (int)r.prtconnsts,
             (int)r.prtena, (int)(r.prtlnsts & 1), (int)(r.prtlnsts >> 1), (int)r.prtspd);
}

// 键鼠口过流：限流开关会自己限流并在解除后恢复，这里只负责提示
static void log_overcurrent(void)
{
    static int prev = 1;
    int now = gpio_get_level(KB_FLG);
    if (now == prev) return;
    prev = now;
    if (!now) ESP_LOGW(TAG, "键鼠口过流（超过 1A 或短路），已自动限流；请拔掉耗电大的设备或改用带电源的 Hub");
    else ESP_LOGI(TAG, "键鼠口过流已解除");
}

// 经 COM 口输出状态，方便不接 S3-B 时单独测试
static void log_task(void *arg)
{
    kmlink_state_t now, prev = {0};
    uint32_t last_reports = 0;
    uint16_t last_x = 0, last_y = 0;
    for (int tick = 1;; tick++) {
        vTaskDelay(pdMS_TO_TICKS(10));
        kminput_snapshot(&now);
        if (now.mods != prev.mods || now.buttons != prev.buttons || memcmp(now.keys, prev.keys, 6))
            ESP_LOGI(TAG, "修饰键 %02X  按键 %02X %02X %02X %02X %02X %02X  鼠标键 %02X", now.mods, now.keys[0],
                     now.keys[1], now.keys[2], now.keys[3], now.keys[4], now.keys[5], now.buttons);
        prev = now;
        if (tick % 100) continue;
        log_port();
        log_overcurrent();
        uint32_t n = kminput_mouse_reports();
        if (n != last_reports)
            ESP_LOGI(TAG, "鼠标 %" PRIu32 " Hz  位移 (%d, %d)", n - last_reports,
                     (int16_t)(now.x - last_x), (int16_t)(now.y - last_y));
        last_reports = n;
        last_x = now.x;
        last_y = now.y;
    }
}

void app_main(void)
{
    const uart_config_t uart = {
        .baud_rate = KMLINK_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, 256, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &uart));
    ESP_ERROR_CHECK(uart_set_pin(LINK_UART, LINK_TX, LINK_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    const gpio_config_t flg = {.pin_bit_mask = 1ULL << KB_FLG, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&flg));

    // USB 在核心 0，发送在核心 1，互不抢占
    xTaskCreatePinnedToCore(sender_task, "sender", 3072, NULL, 10, &sender, 1);
    xTaskCreatePinnedToCore(log_task, "log", 3072, NULL, 1, NULL, 1);
    kminput_overcurrent_pin(KB_FLG);
    kminput_start(0, 0, notify_sender);
}
