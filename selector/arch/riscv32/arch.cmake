# RISC-V 32: the entry and the jump. The flags of the instruction set and of the ABI are those of the profile riscv32/<family> of dmod
# (DMSEL_ARCH_CORE is the family: imafc-ilp32f); no relaxation (-mno-relax: the objects ask the linker for none), no small data:
# nothing is addressed relative to gp (startup.c sets none)
set(DMSEL_ARCH_SOURCES ${CMAKE_CURRENT_LIST_DIR}/startup.c ${CMAKE_CURRENT_LIST_DIR}/jump.c)
if(DMSEL_ARCH_CORE STREQUAL "imafc-ilp32f")
    set(DMSEL_CPU_FLAGS -march=rv32imafc_zicsr_zifencei -mabi=ilp32f -mno-relax -msmall-data-limit=0)
else()
    message(FATAL_ERROR "selector: the RISC-V family '${DMSEL_ARCH_CORE}' has no flags here (selector/arch/riscv32/arch.cmake)")
endif()
