/**
 * MIT License
 *
 * Copyright (c) 2024 Patryk Kubiak
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 *
 * @brief The critical sections of dmod on the RISC-V 32
 *
 * Nested critical sections: the outermost one clears mstatus.MIE (the machine interrupts) and remembers whether it was set; on a core
 * with more harts (DMBOOT_CPU_CORES) it also takes a spinlock shared by them (an atomic swap: the A extension), so that a section of one
 * hart excludes the others too. The exit of the outermost one releases the lock and gives MIE back as it was. Only the instruction set
 * is used: the hart is mhartid, the lock is an amoswap with acquire/release ordering.
 */
#include "dmod.h"
#include <stdbool.h>
#include <stdint.h>

#ifndef DMBOOT_CPU_CORES
#define DMBOOT_CPU_CORES        1
#endif

#define MSTATUS_MIE             0x00000008u

static volatile uint32_t critical_lock_word = 0;                /* 0: free, 1: taken */
static uint32_t critical_nesting[DMBOOT_CPU_CORES];
static bool     critical_saved_mie[DMBOOT_CPU_CORES];

/** The number of the hart that runs (mhartid; the harts of the firmware are numbered from 0) */
static inline uint32_t critical_hart_id( void )
{
    uint32_t hart;
    __asm__ volatile ( "csrr %0, mhartid" : "=r"( hart ) );
    return hart < DMBOOT_CPU_CORES ? hart : 0u;
}

/** Takes the lock of the harts (the interrupts are off); waits as long as another hart holds it */
static void critical_lock( void )
{
#if DMBOOT_CPU_CORES > 1
    uint32_t previous;
    do
    {
        previous = __atomic_exchange_n( &critical_lock_word, 1u, __ATOMIC_ACQUIRE );
    } while( previous != 0u );
#endif
}

static void critical_unlock( void )
{
#if DMBOOT_CPU_CORES > 1
    __atomic_store_n( &critical_lock_word, 0u, __ATOMIC_RELEASE );
#endif
}

/**
 * @brief Assertion: logs the failed condition and stops the hart in the debugger (ebreak)
 *
 * The ebreak is an exception of the core: with a debugger it stops there, without one the handler of the faults takes it
 * (src/arch/riscv32/fault.c) - the process is terminated, or the system restarts when it cannot be contained.
 */
void Dmod_Assert( int Condition, const char* Message, const char* File, int Line, const char* Function )
{
    if( !Condition )
    {
        DMOD_LOG_ERROR( "Assertion failed: %s, at %s:%d in function %s\n", Message, File, Line, Function );
        __asm__ volatile ( "ebreak" ::: "memory" );
    }
}

/**
 * @brief Enter a critical section (nested): the interrupts of the hart off, the other harts excluded
 */
void Dmod_EnterCritical( void )
{
    uint32_t mstatus;
    __asm__ volatile ( "csrrci %0, mstatus, %1" : "=r"( mstatus ) : "i"( MSTATUS_MIE ) : "memory" );

    const uint32_t hart = critical_hart_id();
    if( critical_nesting[hart] == 0u )
    {
        critical_lock();
        critical_saved_mie[hart] = ( mstatus & MSTATUS_MIE ) != 0u;
    }
    critical_nesting[hart]++;
}

/**
 * @brief Exit a critical section: the outermost exit releases the other harts and gives the interrupts back as they were
 */
void Dmod_ExitCritical( void )
{
    const uint32_t hart = critical_hart_id();
    DMOD_ASSERT( critical_nesting[hart] > 0u );

    if( critical_nesting[hart] > 0u )
    {
        critical_nesting[hart]--;
        if( critical_nesting[hart] == 0u )
        {
            const bool enable = critical_saved_mie[hart];
            critical_unlock();
            if( enable )
            {
                __asm__ volatile ( "csrsi mstatus, %0" : : "i"( MSTATUS_MIE ) : "memory" );
            }
        }
    }
}
