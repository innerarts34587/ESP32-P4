idf_component_register(SRCS "kminput.c" "hid_iface.c" "iface_order.c" "kbd_parser.c" "mouse_parser.c" "usb_watch.c" INCLUDE_DIRS "."
                       REQUIRES usb kmlink soc esp_driver_gpio)
# 接在 ESP-IDF 的 USB 主机里：知道 Hub 上哪次识别失败、略过扩展坞自带的非键鼠设备并修剪无用输出端点与 0 间隔。见 kminput.c 的 __wrap_*
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=usbh_dev_set_config_desc" "-Wl,--wrap=ext_hub_port_disable")
