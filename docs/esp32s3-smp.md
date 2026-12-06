# The second core of the ESP32-S3 (SMP)

The chip has two LX7 cores. dmboot runs on the first one (the PRO CPU, core 0); the second one (the APP CPU, core 1) is held in
reset by the ROM. Goal: FreeRTOS SMP, i.e. the threads of dmosi run on both cores. Everything is off by default: the other
ESP32-S3 boards (T-Deck, Elecrow) stay on one core until this is proven on the ESP32-S3-LCD-2.8.

## Where it is

Done (`DMBOOT_START_APP_CPU=ON`, `src/arch/xtensa/lx7/app_cpu*.{c,S}`), measured on the lcd28 board:

- the core is released as ESP-IDF's `start_other_core()` does (clear the stall, enable the clock, pulse the reset, tell the ROM the
  entry); its entry and code are in the IRAM; the stack is 2 kB of the bss; VECBASE is the vector table of the image;
- the buses of its caches are opened (they are shut after a reset: `EXTMEM_ICACHE_CTRL1_REG` SHUT_CORE1_BUS), so it executes the
  code of the flash and reads its data: the self-test sums words of the flash on both cores and compares;
- interrupts on it: the software interrupt "from CPU 0" of the matrix, routed to CPU interrupt 24 (level 4), taken by
  `xt_highint4`, which does not use the RTOS; 100 of them raised by the first core, all taken.

## Why not just switch the FreeRTOS port to two cores

The port (`lib/dmosi-freertos/portable/xtensa_esp32`) is the one from FreeRTOS-Kernel's `ThirdParty/GCC/Xtensa_ESP32`: it is
written for ESP-IDF's *own* FreeRTOS (per-core data of the kernel, `vPortYieldOtherCore`), not for the SMP kernel of FreeRTOS 11
that `lib/freertos` is. With one core it works. On two its handlers of the levels 1-3 would share the scheduler state of the first
core (`pxCurrentTCB`, the nesting of interrupts, the interrupt stack). So the port needs the SMP interface of the kernel
(`configNUMBER_OF_CORES`, `portGET_CORE_ID`, `portYIELD_CORE`, `portGET/RELEASE_TASK_LOCK`, `portGET/RELEASE_ISR_LOCK`,
`portENTER_CRITICAL_FROM_ISR`, ...). The reference is the SMP port of ESP-IDF 5.2 (`components/freertos/FreeRTOS-Kernel-SMP/
portable/xtensa`: `port.c`, `portasm.S`, `portmacro.h`), written against an earlier state of the same kernel.

## What has to change (milestones)

1. **Critical sections of dmod** (`src/arch/xtensa/dmod_critical.c`): today one global nesting counter and "interrupts off".
   With two cores a core has to take a spinlock as well, and the nesting and the saved PS are per core. The heap, the log and
   the lists of dmod depend on it. Needs a spinlock in the internal RAM (`s32c1i` does not work on the external one).
2. **The SMP kernel and port, building** (an option, e.g. `DMBOOT_SMP=ON`; the unicore port stays the default): the interface
   above, `pxCurrentTCBs[]` in the assembly (`portasm.S`), the per-core interrupt stack and nesting, the per-core table of
   interrupt handlers (`_xt_interrupt_table`), the locks as spinlocks in the internal RAM, the cross-core yield (a software
   interrupt of the matrix, as the test of the second core does).
3. **Boot with the second core idle**: the idle tasks of both cores, every other task with the affinity of core 0 only. The
   system behaves as today; core 1 only runs its idle task.
4. **Threads on both cores** (`configUSE_CORE_AFFINITY`): dmosi threads get the affinity of both; stress and soak tests.
5. **What touches the shared hardware**: the flash operations of dmflash suspend the caches, so the second core has to wait in
   the IRAM meanwhile (the level 4 interrupt of the test, made into a "park" request); the interrupts of the peripherals stay
   on core 0 (the matrix of core 0), the faults of a thread on core 1 must reach the same handler (`fault.c` is per core).
6. **Measure**: stacks of the idle tasks, the cost of the locks, the gain (two threads of a CPU loop).

## Risks

- Everything that keeps its state in the external RAM and relies on `s32c1i` (the spinlocks must be in the internal RAM).
- dmosi/dmod code that assumes "interrupts off" is enough for mutual exclusion (grep `Dmod_EnterCritical`, `taskENTER_CRITICAL`).
- Debug breakpoints and the stack guard of dmosi (`dmosi_stack_guard_select`) are per core registers.
- The T-Deck cannot be power cycled: it is never used for this; the lcd28 is the only board for it.

## FPU and the cores

The state of the FPU stays in the core that used it until another thread takes the FPU there (lazy switching), and the registers are caller-saved
(a thread that gives the core up by itself loses them; a preempted one keeps them). A thread that moves to the other core while it holds
FPU state would see the registers of someone else.

- The handler of the "coprocessor disabled" exception (`xtensa_vectors.S`) notes the thread (`port_fpu_pending[core]`), counts the use
  (`port_fpu_count[core]`) and logs the last 8 threads of each core (`port_fpu_log`, TCB pointers).
- `traceTASK_SWITCHED_OUT()` (FreeRTOSConfigArch.h), under the locks of the kernel, pins that thread to its core at its first switch out:
  `uxCoreAffinityMask = 1 << core`. No other core can take the thread before it.
- Work-around for a thread that must not move at all: `dmosi_freertos_thread_create_on_cores(..., DMOSI_FREERTOS_CORES_CURRENT)` or
  `dmosi_freertos_thread_set_cores()` (`dmosi_freertos_smp.h`).
- Test (`-DDMBOOT_SMP=ON -DDMBOOT_SMP_TEST=ON -DDMBOOT_SMP_DEFAULT_AFFINITY=3`): four threads keep a value in f6 while they spin for 12 ms
  (preempted by the tick). With the pin: 0 of 640 lost, the threads split 2+2 over the cores. Without it (`-DDMBOOT_SMP_FPU_NO_PIN=ON`): 116 of 640 lost.
- A pinned thread does not move again, so the load is balanced only by where each thread was first run.

## The test image needs memory

`-DDMBOOT_SMP_TEST=ON` starts nine threads at boot (about 5 kB of stack each, with the guard). On a board whose main heap is ~190 kB (the ESP32-S3-LCD-2.8 has no external RAM heap) that is enough for the module loader to run out
(`dmheap: Unable to allocate ... in any default heap`), the drivers - the display's too - fail to load and the screen stays black. Use the test only to read
its results over JTAG, and flash a build without it to use the board.
