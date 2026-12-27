"""Builds the Bluetooth library's own C files for test_nimble.

Only what talks to the hardware or to the operating system is left out. Those parts
are imitated in fake.c, and flash.c builds one more file. PlatformIO downloads the
library, so that nothing of it has to be kept in this project.
"""

from pathlib import Path

Import("env")

SOURCES = """
nimble/nimble/host/src/ble_att.c
nimble/nimble/host/src/ble_att_clt.c
nimble/nimble/host/src/ble_att_cmd.c
nimble/nimble/host/src/ble_att_svr.c
nimble/nimble/host/src/ble_gap.c
nimble/nimble/host/src/ble_gattc.c
nimble/nimble/host/src/ble_gatts.c
nimble/nimble/host/src/ble_hs_adv.c
nimble/nimble/host/src/ble_hs_atomic.c
nimble/nimble/host/src/ble_hs_cfg.c
nimble/nimble/host/src/ble_hs_conn.c
nimble/nimble/host/src/ble_hs_flow.c
nimble/nimble/host/src/ble_hs_hci.c
nimble/nimble/host/src/ble_hs_hci_evt.c
nimble/nimble/host/src/ble_hs_hci_util.c
nimble/nimble/host/src/ble_hs_id.c
nimble/nimble/host/src/ble_hs_log.c
nimble/nimble/host/src/ble_hs_mbuf.c
nimble/nimble/host/src/ble_hs_misc.c
nimble/nimble/host/src/ble_hs_pvcy.c
nimble/nimble/host/src/ble_l2cap.c
nimble/nimble/host/src/ble_l2cap_sig.c
nimble/nimble/host/src/ble_l2cap_sig_cmd.c
nimble/nimble/host/src/ble_sm.c
nimble/nimble/host/src/ble_sm_cmd.c
nimble/nimble/host/src/ble_sm_sc.c
nimble/nimble/host/src/ble_store.c
nimble/nimble/host/src/ble_store_util.c
nimble/nimble/host/src/ble_uuid.c
nimble/nimble/host/store/config/src/ble_store_config.c
nimble/porting/nimble/src/endian.c
nimble/porting/nimble/src/mem.c
nimble/porting/nimble/src/os_mbuf.c
nimble/porting/nimble/src/os_mempool.c
""".split()

library = Path(env.subst("$PROJECT_LIBDEPS_DIR/$PIOENV/NimBLE-Arduino/src"))
env.Append(
    CCFLAGS=["-isystem", str(library)],
    # The warnings are for the library's authors. The library also takes addresses
    # just outside of arrays, without using them, so this check is only for C++.
    CFLAGS=["-w"],
    CXXFLAGS=["-Wall", "-Wextra", "-fsanitize=undefined", "-fno-sanitize-recover=all"],
    LINKFLAGS=["-fsanitize=undefined"],
)
env.BuildSources(
    "$BUILD_DIR/nimble", str(library), [f"+<{source}>" for source in SOURCES]
)
