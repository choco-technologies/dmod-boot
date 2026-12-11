/**
 * @file esp32p4_private.h
 * @brief ESP32-P4: what the files of src/mcu/esp32p4 give each other
 */
#ifndef ESP32P4_PRIVATE_H
#define ESP32P4_PRIVATE_H

#include <stdint.h>

/** Points mtvec at a trap entry, in the CLIC mode (init.c) */
void dmboot_esp32p4_set_trap_entry( void ( *entry )( void ) );

/** Enables a line of the CLIC that the firmware keeps (init.c) */
void dmboot_esp32p4_enable_line( uint32_t line );

/** The interrupt of the tick (tick.c), dispatched by init.c */
void dmboot_esp32p4_tick_interrupt( void );

#endif /* ESP32P4_PRIVATE_H */
