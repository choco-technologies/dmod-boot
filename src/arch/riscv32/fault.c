/**
 * @brief Fault handling for the RISC-V 32 (the part of the Fault API of dmosi that is the architecture's)
 *
 * What src/arch/armv7/fault.c is for the Cortex-M: an exception of the core that the port of FreeRTOS does not take for itself (it
 * takes the environment call, the yield) lands in freertos_risc_v_application_exception_handler(), is described as a dmosi_fault_t
 * and is offered to the OS with dmosi_thread_fault().
 *
 * If the OS can contain the fault to the process of the thread that was interrupted, the code that faulted is abandoned: a new frame of
 * the port is made at the top of the thread's stack (the stack the OS gives, rewound) so that the return from the exception continues
 * in the entry the OS chose, as if the thread had just been started there, and the TCB points at it. Otherwise nothing can vouch for the
 * state of the system any more: the chip reports the fault and restarts (dmboot_mcu_fatal_fault(), src/mcu/<series>).
 *
 * Before the scheduler starts the port's trap handler cannot be used (it saves the context into the TCB that runs, and there is none):
 * the chip points mtvec at dmboot_riscv_early_trap (startup.S) until vPortSetupTimerInterrupt(), and every exception there is fatal.
 */
#include "dmod.h"
#include "dmosi.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"

/* The chip reports a fault that cannot be contained and restarts (src/mcu/<series>) */
extern void dmboot_mcu_fatal_fault( uint32_t mcause, uint32_t mepc, uint32_t mtval, uint32_t sp ) __attribute__(( noreturn ));

/* port.c of the port: the count of the running interrupt handlers */
extern volatile size_t uxPortInterruptNesting;

/* The TCB that runs; its first member is the top of the stack where the port saved the context */
extern void* volatile pxCurrentTCB;

/* The frame of the port (portContext.h of dmosi-freertos/portable/riscv32_clic), in words from the saved stack pointer: the return
 * address of the exception, mstatus, x1, x5..x31, the critical nesting; with mstatus.FS clean no registers of the FPU follow */
#define FRAME_MEPC              0
#define FRAME_MSTATUS           1
#define FRAME_X1                2
#define FRAME_X5                3                       /* x5..x31 follow: x(n) is at FRAME_X5 + n - 5 */
#define FRAME_X10               ( FRAME_X5 + 10 - 5 )   /* a0: the argument of the entry */
#define FRAME_CRITICAL_NESTING  30
#define FRAME_WORDS             31

#define MCAUSE_CODE_MASK        0x00000FFFu             /* in the CLIC mode mpil, mpie and mpp are above it */
#define MSTATUS_MPIE            0x00000080u
#define MSTATUS_MPP_M           0x00001800u
#define MSTATUS_FS_MASK         0x00006000u
#define MSTATUS_FS_CLEAN        0x00004000u

/* The exception codes of the privileged ISA */
#define CAUSE_FETCH_MISALIGNED  0u
#define CAUSE_FETCH_ACCESS      1u
#define CAUSE_ILLEGAL           2u
#define CAUSE_BREAKPOINT        3u
#define CAUSE_LOAD_MISALIGNED   4u
#define CAUSE_LOAD_ACCESS       5u
#define CAUSE_STORE_MISALIGNED  6u
#define CAUSE_STORE_ACCESS      7u

static inline uint32_t read_mepc( void )
{
    uint32_t value;
    __asm__ volatile ( "csrr %0, mepc" : "=r"( value ) );
    return value;
}

static inline uint32_t read_mtval( void )
{
    uint32_t value;
    __asm__ volatile ( "csrr %0, mtval" : "=r"( value ) );
    return value;
}

/**
 * @brief Describe the exception the core has just taken
 *
 * @param fault Description to fill in
 * @param code The exception code (mcause, bits 11:0)
 * @param frame The context the port saved for the thread
 */
static void describe_fault( dmosi_fault_t* fault, uint32_t code, const uint32_t* frame )
{
    fault->thread = NULL;
    fault->pc = (uintptr_t)read_mepc();                 /* (the frame has the address after it: the port adds 4 for the ecall) */
    fault->sp = (uintptr_t)( frame + FRAME_WORDS );
    fault->has_address = false;
    fault->address = 0;

    switch( code )
    {
        case CAUSE_ILLEGAL:
            fault->type = DMOSI_FAULT_ILLEGAL_INSTRUCTION;
            break;
        case CAUSE_FETCH_MISALIGNED:
        case CAUSE_FETCH_ACCESS:
        case CAUSE_LOAD_MISALIGNED:
        case CAUSE_LOAD_ACCESS:
        case CAUSE_STORE_MISALIGNED:
        case CAUSE_STORE_ACCESS:
            fault->type = DMOSI_FAULT_MEMORY_ACCESS;
            fault->has_address = true;
            fault->address = (uintptr_t)read_mtval();
            break;
        case CAUSE_BREAKPOINT:                          /* (an assertion of dmod: Dmod_Assert) */
        default:
            fault->type = DMOSI_FAULT_UNKNOWN;
            break;
    }
}

/**
 * @brief Make the frame from which the thread continues in the entry the OS chose
 *
 * The frame is at the top of the empty stack: the port restores the registers from it, adds its size to the stack pointer (which is then
 * stack_top) and returns from the exception to the entry, in the machine mode, with the interrupts on and the FPU state clean.
 *
 * @return the new saved stack pointer of the thread
 */
static uint32_t* make_entry_frame( const dmosi_fault_recovery_t* recovery )
{
    uint32_t* frame = (uint32_t*)( (uintptr_t)recovery->stack_top - FRAME_WORDS * sizeof( uint32_t ) );
    uint32_t mstatus;

    __asm__ volatile ( "csrr %0, mstatus" : "=r"( mstatus ) );
    mstatus |= MSTATUS_MPIE | MSTATUS_MPP_M;
    mstatus = ( mstatus & ~MSTATUS_FS_MASK ) | MSTATUS_FS_CLEAN;

    for( uint32_t i = 0; i < FRAME_WORDS; i++ )
    {
        frame[ i ] = 0u;
    }
    frame[ FRAME_MEPC ] = (uint32_t)(uintptr_t)recovery->entry;
    frame[ FRAME_MSTATUS ] = mstatus;
    frame[ FRAME_X10 ] = (uint32_t)(uintptr_t)recovery->arg;
    frame[ FRAME_CRITICAL_NESTING ] = 0u;
    return frame;
}

/**
 * @brief The handler of the exceptions that the port does not take (portASM.S calls it on the stack of the interrupts)
 *
 * @param mcause The cause of the exception (the whole register)
 */
void freertos_risc_v_application_exception_handler( uint32_t mcause )
{
    void* volatile* tcb = pxCurrentTCB;
    uint32_t* frame = ( tcb != NULL ) ? *tcb : NULL;
    const uint32_t code = mcause & MCAUSE_CODE_MASK;

    /* The fault can be offered to the OS only when it interrupted a thread (not an interrupt handler) that had the interrupts on */
    const bool in_thread = ( frame != NULL ) && ( uxPortInterruptNesting == 0u ) && ( ( frame[ FRAME_MSTATUS ] & MSTATUS_MPIE ) != 0u );
    if( in_thread )
    {
        dmosi_fault_t fault;
        dmosi_fault_recovery_t recovery;

        describe_fault( &fault, code, frame );
        if( dmosi_thread_fault( &fault, &recovery ) )
        {
            *tcb = make_entry_frame( &recovery );
            return;
        }
    }

    dmboot_mcu_fatal_fault( mcause, read_mepc(), read_mtval(), ( frame != NULL ) ? (uint32_t)(uintptr_t)( frame + FRAME_WORDS ) : 0u );
}

/**
 * @brief The handler of every exception before the scheduler starts (startup.S: dmboot_riscv_early_trap): there is no thread to contain
 *        it to
 *
 * @param mcause The cause
 * @param sp The stack pointer of the code that took it
 */
void dmboot_riscv_early_fault( uint32_t mcause, uint32_t sp )
{
    dmboot_mcu_fatal_fault( mcause, read_mepc(), read_mtval(), sp );
}
