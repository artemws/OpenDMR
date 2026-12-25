"""src/services/dmr_ep.c (DMR Enhanced Privacy, ARC4 40-bit; Motorola and Hytera flavours) against reference values:
the C test is tests/firmware/dmr_ep_test.c"""
from testlib.cc import CProgram

DMR_EP = CProgram('dmr_ep', sources=('tests/firmware/dmr_ep_test.c', 'src/services/dmr_ep.c'),
                  includes=('src/services',))


def test_dmr_ep(check_c):
    check_c(DMR_EP)


DMR_EP_GLUE = CProgram('dmr_ep_glue', sources=('tests/firmware/dmr_ep_glue_test.c', 'src/dmr/dmr_ep_glue.c',
                                               'src/services/dmr_ep.c'), includes=('src/services', 'src/dmr'))


def test_dmr_ep_glue(check_c):
    check_c(DMR_EP_GLUE)


DMR_EP_KEYS_RETRY = CProgram('dmr_ep_keys_retry', sources=('tests/firmware/dmr_ep_keys_retry_test.c', 'src/dmr/dmr_ep_glue.c',
                                                         'src/services/dmr_ep.c'), includes=('src/services', 'src/dmr'))
DMR_EP_KEYS_ABSENT = CProgram('dmr_ep_keys_absent', sources=('tests/firmware/dmr_ep_keys_absent_test.c', 'src/dmr/dmr_ep_glue.c',
                                                           'src/services/dmr_ep.c'), includes=('src/services', 'src/dmr'))


def test_dmr_ep_keys_retry(check_c):
    check_c(DMR_EP_KEYS_RETRY)


def test_dmr_ep_keys_absent(check_c):
    check_c(DMR_EP_KEYS_ABSENT)
