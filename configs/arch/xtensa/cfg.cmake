# ======================================================================
#               IRQ configuration
# ======================================================================
set(DMBOOT_IRQ_COUNT 32 CACHE STRING "Number of external IRQ lines supported by the target (the interrupts of the CPU)")
set(DMBOOT_IRQ_MAX_HANDLERS_PER_IRQ 4 CACHE STRING "Maximum number of handlers registered per IRQ line")
