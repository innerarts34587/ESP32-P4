set(B ../../touch-side/main)
# 网页：和 S3-B 同一份 CHY.html，web_p4.py 换成 P4 的说法（没有 Wi-Fi、没有 S3-A）。手机经 USB 网卡打开，见 usb_net.c
set(W "${CMAKE_CURRENT_BINARY_DIR}/web")
set(T ../../touch-side/web)
if(KM_NO_PHONE)
    set(WEB "web_none.c")
else()
    set(WEB "${B}/web.c")
    set(PAGES "${W}/CHY.html" "${T}/profile.js" "${T}/hand.js")
endif()
if(NOT CMAKE_BUILD_EARLY_EXPANSION AND NOT KM_NO_PHONE)
    execute_process(COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../web_p4.py" "${CMAKE_CURRENT_SOURCE_DIR}/${T}/CHY.html" "${W}/CHY.html"
                    COMMAND_ERROR_IS_FATAL ANY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${T}/CHY.html" "${CMAKE_CURRENT_SOURCE_DIR}/../web_p4.py")
endif()
# 8K 滑鼠实验版：idf.py -B build-8k -DKM_8K=1 build。高速口改用 TinyUSB 当主机（input_8k.c 取代 kminput.c），不锁全速
if(KM_8K)
    set(INPUT "input_8k.c")
else()
    set(INPUT "husb_fullspeed.c" "hosttest.c")
endif()
idf_component_register(SRCS "${B}/main.c" "${B}/usb.c" "${B}/applink.c" "${B}/usbid.c" ${WEB} "usb_net.c" ${INPUT} "status_led.c" "fusb_phone.c"
                       INCLUDE_DIRS "${B}" "."
                       REQUIRES kminput kmlink mapper esp_driver_uart esp_driver_gpio esp_driver_rmt esp_timer nvs_flash hal usb
                                esp_netif esp_event esp_http_server bootloader_support mbedtls
                       EMBED_TXTFILES ${PAGES})
target_compile_definitions(${COMPONENT_LIB} PRIVATE KM_SINGLE=1)
# 上板测试：idf.py -B build-test -DKM_NO_PHONE=1 build。不开手机 USB，FUSB 留给电脑看键鼠日志（hosttest.c）
if(KM_NO_PHONE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE KM_NO_PHONE=1)
endif()
if(KM_8K)
    # 8K 版整套换成 tinyusb_8k/（官方较新版，原因见那里的 README）：元件的来源档和标头路径都改指过去，managed_components 不动。
    # 不定义 CFG_TUSB_RHPORT1_MODE，免得 esp_tinyusb 启动手机那边时连主机一起启动。主机用 DMA，手机那边照旧
    idf_component_get_property(TUSB espressif__tinyusb COMPONENT_LIB)
    idf_component_get_property(TUSB_DIR espressif__tinyusb COMPONENT_DIR)
    get_filename_component(NEW "${CMAKE_CURRENT_SOURCE_DIR}/../tinyusb_8k" ABSOLUTE)
    foreach(prop SOURCES INCLUDE_DIRECTORIES INTERFACE_INCLUDE_DIRECTORIES)
        get_target_property(v ${TUSB} ${prop})
        string(REPLACE "${TUSB_DIR}" "${NEW}" v "${v}")
        set_target_properties(${TUSB} PROPERTIES ${prop} "${v}")
    endforeach()
    target_sources(${TUSB} PRIVATE "${NEW}/src/host/usbh.c" "${NEW}/src/host/hub.c" "${NEW}/src/class/hid/hid_host.c"
                                   "${NEW}/src/portable/synopsys/dwc2/hcd_dwc2.c")
    target_compile_options(${TUSB} PRIVATE -Wno-type-limits)
    target_compile_definitions(${TUSB} PUBLIC CFG_TUH_ENABLED=1 CFG_TUH_HUB=2 CFG_TUH_DEVICE_MAX=6 CFG_TUH_HID=12 CFG_TUH_ENUMERATION_BUFSIZE=1024
                               CFG_TUH_DWC2_ENDPOINT_MAX=32 CFG_TUH_DWC2_DMA_ENABLE=1 CFG_TUH_MEM_DCACHE_LINE_SIZE=64
                               "CFG_TUH_MEM_ALIGN=__attribute__((aligned(64)))")
else()
    # HUSB 锁在全速（husb_fullspeed.c）：驱动重设控制器后都要再设一次
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=usb_dwc_hal_init" "-Wl,--wrap=usb_dwc_hal_core_soft_reset"
                          "-u __wrap_usb_dwc_hal_init")
endif()
