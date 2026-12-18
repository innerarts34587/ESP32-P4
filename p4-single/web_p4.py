#!/usr/bin/env python3
"""把 S3-B 的网页换成 P4 单板的说法：web_p4.py 来源 CHY.html 输出 CHY.html（编译时由 main/CMakeLists.txt 执行）。
找不到要换的句子，或换完还留著 S3-A／S3-B／热点的字，就让编译失败，免得网页改了这里没跟上。"""
import os, re, sys

RULES = [   # (原文, 换成, 次数)
    ('const P4 = false; ', 'const P4 = true; ', 1),
    ('连不到 S3-B，请确认已连上它的 Wi-Fi', '连不到 P4，请确认灯是青色（调键位模式）', 1),
    ('已写入 S3-B，马上生效', '已写入 P4，按「完成」回游戏后生效', 1),
    ('连上 Wi-Fi 后再写入', '重新连上后再写入', 1),
    ('（要先连上 S3-B 的 Wi-Fi）', '（要先按 BOOT 进调键位模式）', 1),
    ('马上生效，断电也会保留。</p>', '按最上面的「完成」回游戏后生效，断电也会保留。</p>', 1),
    ('，手机上也会真的点下去。可以用电脑开网页、手机开游戏，一边按一边对照。', '。调键位时 P4 是网卡，手机不会真的点下去，要按「完成」回游戏才能实际试。', 1),
    ('等待绑定时 S3-B 会暂停触控，绑好后自动恢复。', '', 1),
    ('方向选错时按键会点到画面的另一侧，换另一个方向保存即可。开著 APP 时会自动跟随手机方向。', '方向选错时按键会点到画面的另一侧，换另一个方向保存即可。iPhone 要自己选对。', 1),
]

src, dst = sys.argv[1:3]
s = open(src, encoding='utf-8').read()
s, n = re.subn(r'  <!-- wifi -->\n.*?  <!-- /wifi -->\n', '  <p class="foot" id="diag" hidden></p>\n' if 'id="diag"' in re.search(r'<!-- wifi -->.*?<!-- /wifi -->', s, re.S)[0] else '', s, flags=re.S)
assert n == 1, '找不到 Wi-Fi 那一段'
for a, b, k in RULES:
    assert s.count(a) == k, f'「{a}」出现 {s.count(a)} 次，应该是 {k} 次'
    s = s.replace(a, b)
s = s.replace('请确认已连上 S3-B 的 Wi-Fi', '请确认灯是青色（调键位模式）')
s = re.sub(r'(?<![:\'"`/])//[^\n]*S3-[^\n]*', '', s)      # 注解不用换
s = re.sub(r'S3-[AB]', 'P4', s)
os.makedirs(os.path.dirname(dst), exist_ok=True)
if not os.path.exists(dst) or open(dst, encoding='utf-8').read() != s:
    open(dst, 'w', encoding='utf-8').write(s)
