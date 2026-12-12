#include "crash/crash.h"

#include <cmsis_core.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/arch/cpu.h>
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/util.h>

#define SRAM_START        ((uintptr_t)CONFIG_SRAM_BASE_ADDRESS)
#define SRAM_END          (SRAM_START + (uintptr_t)CONFIG_SRAM_SIZE * 1024u)
#define FRAME_WORDS       8u
#define FRAME_PC_WORD     6u
#define XPSR_EXCEPTION_NR 0x1FFu

static struct crash_cpu cpu;

static bool in_sram(uintptr_t addr, size_t len)
{
    return addr >= SRAM_START && addr <= SRAM_END - len;
}

static bool thread_frame_find(const struct arch_esf *esf, uintptr_t *frame)
{
    const uintptr_t psp = __get_PSP();

    if ((esf->basic.xpsr & XPSR_EXCEPTION_NR) != 0) {
        return false;
    }
    if (!in_sram(psp, FRAME_WORDS * sizeof(uint32_t))) {
        return false;
    }
    if (((const uint32_t *)psp)[FRAME_PC_WORD] != esf->basic.pc) {
        return false;
    }
    *frame = psp;
    return true;
}

void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf)
{
    const struct k_thread *thread = k_current_get();
    const char *name = thread != NULL ? k_thread_name_get((k_tid_t)thread) : NULL;
    uintptr_t frame;

    memset(&cpu, 0, sizeof(cpu));
    if (esf != NULL) {
        cpu.pc = esf->basic.pc;
        cpu.lr = esf->basic.lr;
        cpu.xpsr = esf->basic.xpsr;
        if (thread_frame_find(esf, &frame)) {
            cpu.sp = crash_frame_sp((uint32_t)frame, esf->basic.xpsr);
            if (in_sram(cpu.sp, sizeof(cpu.stack))) {
                memcpy(cpu.stack, (const void *)(uintptr_t)cpu.sp, sizeof(cpu.stack));
            }
        }
    }
    if (name != NULL) {
        strncpy(cpu.thread, name, sizeof(cpu.thread));
    }
    crash_capture_fatal(reason, &cpu);
    LOG_PANIC();
    crash_capture_fatal_log();
    sys_reboot(SYS_REBOOT_COLD);
}
