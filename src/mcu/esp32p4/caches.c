/**
 * @file caches.c
 * @brief ESP32-P4: the code the module loader has written reaches the instruction fetch (Dmod_SyncCode)
 *
 * The internal RAM (L2MEM) and the external memories (the flash, the PSRAM: through the L2 cache) are seen through the L1 caches of the
 * core, and the instruction cache does not see what the data cache holds. A module that the loader has written into the memory is
 * written back from the L1 data cache (to the RAM, or to the L2 cache that the instruction fetch reads the PSRAM through), the lines of
 * the instruction caches that may hold what was there before are dropped, and the hart drops what it has fetched (fence.i). The
 * functions of the cache are the ROM's (esp32p4.rom.ld).
 */
#include <stddef.h>
#include <stdint.h>
#include "dmod.h"
#include "rom/cache.h"

void Dmod_SyncCode( const void* Address, size_t Size )
{
    if( Address == NULL || Size == 0 )
    {
        return;
    }
    const uint32_t address = (uint32_t)(uintptr_t)Address;

    Cache_WriteBack_Addr( CACHE_MAP_L1_DCACHE, address, (uint32_t)Size );
    Cache_Invalidate_Addr( CACHE_MAP_L1_ICACHE_MASK, address, (uint32_t)Size );
    __asm__ volatile ( "fence rw, rw\n\tfence.i" ::: "memory" );
}
