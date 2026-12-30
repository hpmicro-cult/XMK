/*
 * Copyright (c) HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include <stdint.h>
#include "riscv/riscv_core.h"
#include "hpm_csr_regs.h"

extern void error_handler(void);

volatile uint32_t exception_cause;
volatile uint32_t exception_epc;
volatile uint32_t exception_tval;

__attribute__((noreturn)) void __assert_func(const char *file, int line, const char *func, const char *expr)
{
    (void)file;
    (void)line;
    (void)func;
    (void)expr;

    error_handler();
    while (1)
        ;
}

void exception_entry(uintptr_t *regs)
{
    (void)regs;

    exception_cause = read_csr(CSR_MCAUSE);
    exception_epc   = read_csr(CSR_MEPC);
    exception_tval  = read_csr(CSR_MTVAL);

    while (1)
        ;
}
