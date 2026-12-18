# P4 单板：一块 ESP32-P4 取代 S3-A＋S3-B。高速 USB 口（板上 HUSB）当主机读键鼠，全速口（FUSB）当触控屏接手机。
# 晶片 v3.2，要用 ESP-IDF 5.5.6（本工作树的 .tools/esp-idf-v5.5.6），主项目的 5.5.1 编不了。
# 程式直接沿用 touch-side/main（映射、手机 USB、APP 通讯）和 input-side/components/kminput（读键鼠）。
cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "../common" "../input-side/components")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(p4_single)
