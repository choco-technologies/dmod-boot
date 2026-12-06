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

/** @brief The counter the second core increments (it moves while the core runs) */
uint32_t dmboot_app_cpu_counter( void );

#endif // DMBOOT_APP_CPU_H
