#!/usr/bin/env python3
"""Regenerates the UI Roboto fonts with Latin-1 and Latin Extended-A (the accented letters of Western and Central
European languages, Turkish ...) and Cyrillic (Russian, Ukrainian ..., #710), and the large frequencies' digits in Saira SemiBold (freq_text.c).

  python tools/fonts/regen_fonts.py
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TTF = os.path.join(HERE, 'ttf', 'RobotoCondensed-VF.ttf')
SAIRA = os.path.join(HERE, 'ttf', 'Saira-VF.ttf')
MKFONT = os.path.join(HERE, 'mkfont.py')

# (variable_name, size, weight, extra_args). Medium, not Regular, for the text sizes: Regular's strokes looked faint on the
# radio, beside the Medium Chinese font (mkfont_pack.py)
FONTS = [
    ('font_roboto12', 12, 'Medium', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),
    ('font_roboto12_bold', 12, 'Bold', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),
    ('font_roboto14', 14, 'Medium', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),
    ('font_roboto17', 17, 'Medium', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),
    ('font_roboto17_bold', 17, 'Bold', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),
    ('font_roboto20', 20, 'Medium', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),
    ('font_roboto22', 22, 'Medium', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),
    ('font_roboto24_bold', 24, 'Bold', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),  # dual watch: a path's channel name
    ('font_roboto32_bold', 32, 'Bold', ['--latin-ext', '--cyrillic', '--ext-from', '0xA0']),
    ('font_roboto44_bold', 44, 'Bold', []),  # ASCII only: times, frequencies, callsigns (qso_panel.c: 32 px otherwise)
]

# The large frequencies (freq_text.c): the digits large, the last ones (10 Hz) small, as the radios show them
SAIRA_FONTS = [
    ('font_saira40_semibold', 40, 'SemiBold', ['--chars', '0123456789. ']),
    ('font_saira22_semibold', 22, 'SemiBold', ['--chars', '0123456789. ']),
    ('font_saira30_semibold', 30, 'SemiBold', ['--chars', '0123456789. ']),  # the channel screen's
    ('font_saira17_semibold', 17, 'SemiBold', ['--chars', '0123456789. ']),  # the dual watch's too
]

for name, size, weight, extra in FONTS:
    cmd = [sys.executable, MKFONT, TTF, str(size), name, '--weight', weight] + extra
    subprocess.check_call(cmd)
for name, size, weight, extra in SAIRA_FONTS:
    cmd = [sys.executable, MKFONT, SAIRA, str(size), name, '--weight', weight, '--licence', 'OFL-Saira.txt'] + extra
    subprocess.check_call(cmd)

# The grid's tiles (grid_view.c): Atkinson Hyperlegible, drawn anti-aliased (font.c), Latin only (Han: Roboto 17 px)
ATKINSON = os.path.join(HERE, 'ttf', 'AtkinsonHyperlegible-Regular.ttf')
subprocess.check_call([sys.executable, MKFONT, ATKINSON, '15', 'font_atkinson15', '--latin-ext', '--ext-from', '0xA0',
                       '--licence', 'OFL-AtkinsonHyperlegible.txt'])
