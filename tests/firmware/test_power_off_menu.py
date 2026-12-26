"""src/services/input.c's power off in a settings menu with src/services/settings.c, src/drivers/flash.c on a simulated
flash: a menu change (kept at once) is saved with one erase, nothing changed means no erase. The C test is
tools/power/test_power_off_menu.c"""
from testlib.cc import CProgram

SRC = ('config', 'hal', 'drivers', 'services', 'app', 'ui', 'ui/text', 'graphics', 'freertos/include',
       'freertos/portable/CK803')
POWER_OFF_MENU = CProgram('power_off_menu',
                          sources=('tools/power/test_power_off_menu.c', 'tools/custom_data/flashsim.c',
                                   'src/services/settings.c', 'src/services/codeplug.c', 'src/services/custom_data.c',
                                   'src/drivers/flash.c'),
                          includes=('tools/custom_data', *('src/' + d for d in SRC)),
                          flags=('-Wno-type-limits',  # settings.c range checks on unsigned fields
                                 # clang on arm64: the CPU's register asm in src/hal/hal.h and
                                 # src/freertos/portable/CK803/portmacro.h, never called on the PC
                                 '-Wno-asm-operand-widths'))


def test_power_off_menu(check_c):
    check_c(POWER_OFF_MENU)
