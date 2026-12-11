/**
 * @file dmboot_esp32p4_irq.h
 * @brief ESP32-P4: the lines of the CLIC
 *
 * The interrupt matrix routes a source (a peripheral: soc/interrupts.h of ESP-IDF) to one of the 32 external lines of the CLIC of the
 * core (the CLIC ids 16..47: CLIC_EXT_INTR_NUM_OFFSET). A line is a fixed number, the same way as on the ESP32-S3: the firmware keeps
 * the ones below, a driver module takes a line of its own and
 *   - writes the number of the line into the map register of its source (INTERRUPT_CORE0_<source>_INT_MAP_REG),
 *   - registers DMOD_IRQ_HANDLER(<line>) - the firmware calls Dmod_IrqAll(<line>) for every line it does not keep,
 *   - sets the enable bit of the line in the CLIC (CLIC_INT_IE of CLIC_INT_CTRL_REG(CLIC_EXT_INTR_NUM_OFFSET + <line>)).
 * The firmware has set up every line already: the machine mode, level triggered, all of them at the same level (the handlers do not
 * nest), disabled.
 */
#ifndef DMBOOT_ESP32P4_IRQ_H
#define DMBOOT_ESP32P4_IRQ_H

#define DMBOOT_ESP32P4_IRQ_LINES        32      /**< the external lines of the CLIC */
#define DMBOOT_ESP32P4_IRQ_TICK         1       /**< the tick of the RTOS (the SYSTIMER, its target 0) */

#endif /* DMBOOT_ESP32P4_IRQ_H */
