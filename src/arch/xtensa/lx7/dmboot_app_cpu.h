#ifndef DMBOOT_APP_CPU_H
#define DMBOOT_APP_CPU_H

#include <stdint.h>

/** Marks the state structure of the second core in the RAM (for JTAG: g_dmboot_app_cpu) */
#define DMBOOT_APP_CPU_MAGIC    0x41505043U     /* "APPC" */

/** State of the second core */
typedef enum
{
    DMBOOT_APP_CPU_OFF = 0,     //!< Not started
    DMBOOT_APP_CPU_STARTING,    //!< The first core has released it, it has not reported yet
    DMBOOT_APP_CPU_RUNNING,     //!< It runs
    DMBOOT_APP_CPU_STOPPED,     //!< It has been asked to stop and is parked
} dmboot_app_cpu_state_t;

/**
 * @brief Start the second core of the chip
 *
 * @return 0 when it runs; -EBUSY when it has been started; -ETIMEDOUT when it did not report in 100 ms; -ENODEV when what
 *         reported is not the second core
 */
int dmboot_app_cpu_start( void );

/**
 * @brief Check what the second core can do: run code of the flash and read its data (the sum it computed against the first core's),
 *        and take interrupts (the first core raises them, each is waited for)
 *
 * @param interrupts    How many interrupts to raise
 * @return 0 when all is as it should be; -ENODEV when the core does not run; -EAGAIN when it has not run its part yet;
 *         -EIO when the sums differ; -ETIMEDOUT when an interrupt was not taken
 */
int dmboot_app_cpu_selftest( unsigned int interrupts );

/**
 * @brief Both cores increment a shared variable `count` times each, in critical sections of dmod (Dmod_EnterCritical), and then
 *        the same without them
 *
 * With the sections no update may be lost; without them some are (the test shows that it can fail).
 *
 * @param count         The increments of each core
 * @param lost_locked   The updates lost with the critical sections (must be 0)
 * @param lost_unlocked The updates lost without them
 * @return 0 when the test ran, a negative errno otherwise
 */
int dmboot_app_cpu_critical_test( uint32_t count, uint32_t* lost_locked, uint32_t* lost_unlocked );

/** @brief The counter the second core increments (it moves while the core runs) */
uint32_t dmboot_app_cpu_counter( void );

#endif // DMBOOT_APP_CPU_H
