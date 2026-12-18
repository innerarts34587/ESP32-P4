"""从 usb.c 撷取 iOS 触控板与绝对滑鼠报告程式码供 test_ios_pad.c 直接测试固件本体。"""
import sys

s = open(sys.argv[1], encoding="utf-8").read()
st = s[
    s.index("typedef struct __attribute__((packed)) {\n    struct __attribute__((packed)) { uint8_t flags;")
    : s.index("_Static_assert(sizeof(pad_report_t)")
]
abs_st = s[
    s.index("typedef struct __attribute__((packed)) { uint8_t buttons; uint16_t x, y; } abs_mouse_report_t;")
    : s.index("_Static_assert(sizeof(abs_mouse_report_t)")
]
body1 = s[s.index("#define PAD_DUMMY") : s.index("// 诊断：每次手指按下")]
body2 = s[s.index("static bool send_pad") : s.index("bool usb_send_touch(")]
body3 = s[s.index("#define IOS_ABS_MARGIN") :]
print(st + "\n" + abs_st + "\n" + body1 + "\n" + body2 + "\n" + body3)
