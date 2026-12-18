TinyUSB master，提交 b33303aed9e4110bbbffa01d434cfc2d744e3c2b（2026-12-13），只留 src（portable 只留 synopsys/dwc2）和 lib/networking。
只有 8K 滑鼠实验版（-DKM_8K=1）用它取代 managed_components 的 0.21.0：旧版主机驱动会让滑鼠通道永远停住
（官方 2026-09-02 一批修正和 2026-11-25 的 5efe17f3a 才修好）。
唯一改动：src/device/usbd.h 的 TUD_CDC_NCM_DESCRIPTOR 可只给 9 个参数（乐鑫版本来就这样，搜「本专案加的」）。
