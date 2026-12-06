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
 * @brief Critical section implementation for Xtensa LX7 (ESP32-S3) architecture
 * @date  2024-11-06
 * @author Patryk Kubiak <patryk.kubiak90@gmail.com>
 *
 * Implements nested critical sections by saving/restoring the PS (Processor
 * State) register's interrupt level.  On entry the interrupt level is raised
 * to 15 (all interrupts masked); on exit the original PS is restored when the
 * outermost critical section is left.
 *
 * The chip has two cores that can run at once (the second one is started by
 * app_cpu.c): masking the interrupts of one core does not keep the other one
 * out. So the outermost entry of a core also takes a spinlock (the compare and
 * set of the core, S32C1I: the word has to be in the internal RAM, which a
 * static of the firmware is) and the nesting and the saved PS are per core.
 * With one core running the lock is never contended.
 *
 * Using the Xtensa RSIL (Read and Set Interrupt Level) instruction ensures
 * that the read-modify-write is atomic.
 */

#include "dmod.h"
#include <stdint.h>

#define CRITICAL_CORES  2U

static volatile uint32_t lock_owner = 0;                    /* 0: free, otherwise the number of the core that holds it + 1 */
static uint32_t critical_nesting[CRITICAL_CORES];
static uint32_t saved_ps[CRITICAL_CORES];

/** The number of the running core: bit 13 of PRID (0xcdcd for the first core, 0xabab for the second one) */
static inline uint32_t critical_core_id( void )
{
    uint32_t prid;
    __asm__ volatile ( "rsr.prid %0" : "=a"( prid ) );
    return ( prid >> 13 ) & 1U;
}

/** Take the spinlock for a core (interrupts are masked already); waits as long as the other core holds it */
static void critical_lock( uint32_t core )
{
    uint32_t previous;
    do
    {
        previous = core + 1U;
        __asm__ volatile (
            "wsr.scompare1 %1\n"
            "s32c1i %0, %2, 0\n"           /* if the word is 0 (free) store the owner; previous := what was there */
            : "+a"( previous )
            : "a"( 0 ), "a"( &lock_owner )
            : "memory"
        );
    } while( previous != 0U );
}

/**
 * @brief Assertion handler for critical section functions
 */
void Dmod_Assert( int Condition, const char* Message, const char* File,
                  int Line, const char* Function )
{
    if( !Condition )
    {
        DMOD_LOG_ERROR( "Assertion failed: %s, at %s:%d in function %s\n",
                        Message, File, Line, Function );
        __asm__ volatile ( "break 1, 15" );  /* Xtensa debug breakpoint */
        while( 1 );
    }
}

/**
 * @brief Enter critical section
 *
 * Raises PS.INTLEVEL to 15, masking all interrupts of the core, and takes the lock of the chip.  Saves the original PS
 * only for the outermost nesting level so that it can be restored on exit.
 */
void Dmod_EnterCritical( void )
{
    uint32_t ps;
    __asm__ volatile (
        "rsil %0, 15\n"   /* read PS into ps, then set INTLEVEL = 15 */
        : "=a"( ps )
        :
        : "memory"
    );
    uint32_t core = critical_core_id();
    if( critical_nesting[core] == 0 )
    {
        critical_lock( core );
        saved_ps[core] = ps;
    }
    critical_nesting[core]++;
}

/**
 * @brief Exit critical section
 *
 * Decrements the nesting counter of the core.  When the counter reaches zero the lock is released and the original PS is
 * written back, re-enabling interrupts at the level they had before the outermost Dmod_EnterCritical() call.
 */
void Dmod_ExitCritical( void )
{
    uint32_t core = critical_core_id();
    DMOD_ASSERT( critical_nesting[core] > 0 );

    if( critical_nesting[core] > 0 )
    {
        critical_nesting[core]--;
        if( critical_nesting[core] == 0 )
        {
            uint32_t ps = saved_ps[core];
            __asm__ volatile ( "memw" ::: "memory" );   /* what was written in the section is visible before the lock is */
            lock_owner = 0;
            __asm__ volatile (
                "wsr    %0, PS\n"
                "rsync\n"
                :
                : "a"( ps )
                : "memory"
            );
        }
    }
}
