#!/usr/bin/env python3
"""Remove the invalid TMR1/8-only OEN gate from the course motor driver.

TMR2/4/9 are general-purpose timers.  Their outputs are enabled by the
per-channel CxEN bits in CCTRL; BRK.OEN (offset +0x44) is only meaningful for
the advanced timers TMR1/TMR8 and reads back as 0 on these timers.  The old
verification therefore rejected every valid motor_init().

2026-12-22 note: src-course/motor.c now includes the iCar pin remap
(TMR4/TMR9/TMR2/TMR1) and the TMR1-only OEN rule; this script is kept for
the historical 2026-12-08 serial tree and becomes a no-op on the new source.

This script changes only motor.c:
  * drops the three tmr_output_enable(TMR2/4/9, TRUE) calls;
  * verifies PR/DIV/TMREN and the real CxEN bits in CCTRL instead of OEN.

The isolated tree already contains the USART1 PA9/PA10 log fix and the heap
fix; neither is touched here.
"""
import difflib
import shutil
import sys
from pathlib import Path

ROOT = Path("/home/chest/ohos-task4-serial")
MOTOR_C = ROOT / "vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c"
BACKUP = Path(__file__).resolve().parent / "orig" / "motor.c"
PATCH = Path("/mnt/e/project_jetsonSmartCar/exp_2/task4/runfix/motor_oen_fix.patch")

OLD_ENABLE = (
    "    tmr_output_enable(TMR2, TRUE);\n"
    "    tmr_output_enable(TMR4, TRUE);\n"
    "    tmr_output_enable(TMR9, TRUE);\n"
    "    tmr_counter_enable(TMR2, TRUE);\n"
)
NEW_ENABLE = (
    "    /* TMR2/4/9 are general-purpose timers: they have no TMR1/8 BRK.OEN\n"
    "     * gate.  tmr_output_channel_config() above already set the real\n"
    "     * per-channel CxEN bits in CCTRL; enable the counter directly. */\n"
    "    tmr_counter_enable(TMR2, TRUE);\n"
)

OLD_VERIFY = """static int motor_verify_timer(tmr_type *tmr, const char *name)
{
    if (tmr->pr != (MOTOR_PWM_PERIOD - 1) || tmr->div != 1 ||
        tmr->ctrl1_bit.tmren != 1 || tmr->brk_bit.oen != 1) {
        printf("[MOTOR] verify %s NG: pr=%lu div=%lu tmren=%lu oen=%lu\\n",
               name, (unsigned long)tmr->pr, (unsigned long)tmr->div,
               (unsigned long)tmr->ctrl1_bit.tmren,
               (unsigned long)tmr->brk_bit.oen);
        return -1;
    }
    return 0;
}
"""
NEW_VERIFY = """static int motor_verify_timer(tmr_type *tmr, const char *name,
                              uint32_t channel_mask)
{
    uint32_t cctrl = tmr->cctrl;

    if (tmr->pr != (MOTOR_PWM_PERIOD - 1) || tmr->div != 1 ||
        tmr->ctrl1_bit.tmren != 1 ||
        (cctrl & channel_mask) != channel_mask) {
        printf("[MOTOR] verify %s NG: pr=%lu div=%lu tmren=%lu "
               "cctrl=0x%lx want=0x%lx\\n",
               name, (unsigned long)tmr->pr, (unsigned long)tmr->div,
               (unsigned long)tmr->ctrl1_bit.tmren,
               (unsigned long)cctrl, (unsigned long)channel_mask);
        return -1;
    }
    return 0;
}
"""

OLD_CALLS = """    if (motor_verify_timer(TMR2, "TMR2") != 0 ||
        motor_verify_timer(TMR4, "TMR4") != 0 ||
        motor_verify_timer(TMR9, "TMR9") != 0) {
        return -1;
    }
"""
NEW_CALLS = """    if (motor_verify_timer(TMR2, "TMR2",
                           MOTOR_CCTRL_C1EN | MOTOR_CCTRL_C2EN |
                           MOTOR_CCTRL_C3EN | MOTOR_CCTRL_C4EN) != 0 ||
        motor_verify_timer(TMR4, "TMR4",
                           MOTOR_CCTRL_C3EN | MOTOR_CCTRL_C4EN) != 0 ||
        motor_verify_timer(TMR9, "TMR9",
                           MOTOR_CCTRL_C1EN | MOTOR_CCTRL_C2EN) != 0) {
        return -1;
    }
"""

OLD_READY = "static uint8_t g_motor_ready;\n"
NEW_READY = """static uint8_t g_motor_ready;

/* TMR2/4/9 channel-enable bits in CCTRL (offset 0x20).  These are the real
 * output enables for general-purpose timers; TMR1/8's BRK.OEN is not valid
 * here and must not be read or written. */
#define MOTOR_CCTRL_C1EN (1UL << 0)
#define MOTOR_CCTRL_C2EN (1UL << 4)
#define MOTOR_CCTRL_C3EN (1UL << 8)
#define MOTOR_CCTRL_C4EN (1UL << 12)
"""


def replace_once(text, old, new, label):
    count = text.count(old)
    if count != 1:
        raise SystemExit("%s: expected 1 occurrence, found %d" % (label, count))
    return text.replace(old, new, 1)


def main():
    if "ohos-task4-serial" not in str(ROOT):
        raise SystemExit("refusing unexpected tree: " + str(ROOT))
    source = MOTOR_C.read_text(encoding="utf-8")
    # 2026-12-22: src-course already carries the iCar pin mapping and the
    # TMR1-only OEN rule; this legacy OEN-only patch step becomes a no-op.
    if "MOTOR_CCTRL_C2CEN" in source and "TMR1_MUX_11" in source:
        print("already fixed (iCar pin mapping + TMR1-only OEN in src-course)")
        return 0
    if "tmr_output_enable" not in source and "brk_bit.oen" not in source:
        print("already fixed")
        return 0
    if "MOTOR_CCTRL_C1EN" in source:
        raise SystemExit("partial patch already present")

    BACKUP.parent.mkdir(parents=True, exist_ok=True)
    if not BACKUP.exists():
        shutil.copy2(MOTOR_C, BACKUP)

    new = replace_once(source, OLD_READY, NEW_READY, "channel masks")
    new = replace_once(new, OLD_ENABLE, NEW_ENABLE, "output enable calls")
    new = replace_once(new, OLD_VERIFY, NEW_VERIFY, "verify function")
    new = replace_once(new, OLD_CALLS, NEW_CALLS, "verify calls")

    if "tmr_output_enable" in new or "brk_bit.oen" in new:
        raise SystemExit("OEN reference still present after patch")
    MOTOR_C.write_text(new, encoding="utf-8")

    diff = difflib.unified_diff(
        source.splitlines(), new.splitlines(),
        fromfile="a/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c",
        tofile="b/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c",
        lineterm="")
    PATCH.parent.mkdir(parents=True, exist_ok=True)
    PATCH.write_text("\n".join(diff) + "\n", encoding="utf-8")

    print("patched:", MOTOR_C)
    print("backup:", BACKUP)
    print("patch:", PATCH)
    return 0


if __name__ == "__main__":
    sys.exit(main())
