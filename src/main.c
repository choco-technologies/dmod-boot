#define DMOD_ENABLE_REGISTRATION
#include <string.h>
#include "dmod.h"
#include "dmlog.h"
#include "dmheap.h"
#include "dmvfs.h"
#include "dmenv.h"
#include "dmlist.h"
#include "dmosi.h"

extern void* __logs_start__;
extern void* __logs_end__;
extern void* __dmod_inputs_start;
extern void* __dmod_inputs_end;
extern void* __heap_start__;
extern void* __heap_end__;
extern void* __dma_start__;
extern void* __dma_end__;
extern void* __startup_dmp_start;
extern void* __startup_dmp_end;
extern void* __startup_dmp_size;
extern void* __user_data_start;
extern void* __user_data_end;
extern void* __user_data_size;
extern void* __modules_dmp_start;
extern void* __modules_dmp_end;
extern void* __modules_dmp_size;
extern void* __root_fs_start;
extern void* __root_fs_end;
extern void* __config_fs_start;
extern void* __config_fs_end;
extern void* __config_fs_size;
extern void* __eviews_fs_start;
extern void* __eviews_fs_end;
extern void* __eviews_fs_size;
extern void* __license_fs_start;
extern void* __license_fs_end;

void delay(int cycles)
{
    for(volatile int i = 0; i < cycles; i++);
}

static void load_embedded_startup_dmp(void)
{
    void* startup_dmp_start = &__startup_dmp_start;
    void* startup_dmp_end   = &__startup_dmp_end;
    size_t startup_dmp_size = (size_t)((uintptr_t)startup_dmp_end - (uintptr_t)startup_dmp_start);
    if(startup_dmp_size > 0)
    {
        DMOD_LOG_INFO("Loading startup.dmp from ROM: addr=0x%X, size=%u bytes\n", 
                      (uintptr_t)startup_dmp_start, (unsigned int)startup_dmp_size);
        
        Dmod_Context_t* startup_ctx = Dmod_Load(startup_dmp_start, startup_dmp_size);
        if(startup_ctx != NULL)
        {
            DMOD_LOG_INFO("Startup package loaded successfully\n");

            // Check module type and handle accordingly
            Dmod_ModuleType_t moduleType = Dmod_GetModuleType( startup_ctx );
            if( moduleType == Dmod_ModuleType_Library )
            {
                if( !Dmod_Enable( startup_ctx, false, NULL ) )
                {
                    DMOD_LOG_ERROR("Failed to start application module\n");
                }
            }
            else if( moduleType == Dmod_ModuleType_Application )
            {
                DMOD_LOG_INFO("Startup module is an application module\n");
                char argv0[] = "startup.dmp";
                char* argv[] = { argv0 };
                int argc = 1;
                if( Dmod_Run(startup_ctx, argc, argv) != 0 )
                {
                    DMOD_LOG_ERROR("Failed to run application module\n");
                }
            }
            else
            {
                DMOD_LOG_ERROR("Startup module has unknown module type: %d\n", moduleType);
            }
        }
        else
        {
            DMOD_LOG_ERROR("Failed to load startup.dmp package\n");
        }
    }
    else
    {
        DMOD_LOG_INFO("No startup.dmp embedded in ROM\n");
    }
}

/**
 * @brief Read module name from input command
 * 
 * @param input Input command string
 * @param module_name Buffer to store the module name
 * @param module_name_size Size of the module name buffer
 * 
 * @return true if module name was read successfully, false otherwise
 */
static bool read_module_name_from_input(const char* input, char* module_name, size_t module_name_size)
{
    while(*input != ' ') input++; // Skip leading spaces
    while(*input == ' ') input++; // Skip leading spaces

    const char* name_start = input;
    size_t name_len = strcspn(name_start, "\n");
    if(name_len == 0 || name_len >= module_name_size)
    {
        return false;
    }

    strncpy(module_name, name_start, name_len);
    module_name[name_len] = '\0';
    return true;
}

/**
 * @brief Prepare argv array from input command
 * 
 * @param input Input command string
 * @param argv_out Pointer to store the allocated argv array
 * @param argc_out Pointer to store the argument count
 * @param module_name Buffer to store the module name
 * @param module_name_len Size of the module name buffer
 * 
 * @return true if argv was prepared successfully, false otherwise
 */
static bool prepare_argv_for_run(const char* input, char*** argv_out, int* argc_out, char* module_name, size_t module_name_len)
{
    // skip command
    while(*input != ' ') input++; // Skip leading spaces
    while(*input == ' ') input++; // Skip leading spaces

    // Read module name
    const char* name_start = input;
    size_t name_len = strcspn(name_start, " \n");
    if(name_len == 0 || name_len >= module_name_len)
    {
        return false;
    }
    strncpy(module_name, name_start, name_len);
    module_name[name_len] = '\0';

    // Count arguments
    int argc = 0;
    const char* ptr = input;
    while(*ptr != '\0' && *ptr != '\n')
    {
        while(*ptr == ' ') ptr++;
        if(*ptr != '\0' && *ptr != '\n')
        {
            argc++;
            while(*ptr != ' ' && *ptr != '\0' && *ptr != '\n') ptr++;
        }
    }

    // Allocate argv array
    char** argv = (char**)Dmod_MallocEx(sizeof(char*) * argc, module_name);
    if(argv == NULL)
    {
        return false;
    }

    // Fill argv array
    ptr = input;
    int index = 0;
    while(*ptr != '\0' && *ptr != '\n' && index < argc)
    {
        while(*ptr == ' ') ptr++;
        if(*ptr != '\0' && *ptr != '\n')
        {
            const char* arg_start = ptr;
            while(*ptr != ' ' && *ptr != '\0' && *ptr != '\n') ptr++;
            size_t arg_len = (size_t)(ptr - arg_start);
            argv[index] = (char*)Dmod_MallocEx(arg_len + 1, module_name);
            if(argv[index] == NULL)
            {
                // Free previously allocated args
                for(int j = 0; j < index; j++)
                {
                    Dmod_FreeEx(argv[j], false);
                }
                Dmod_FreeEx(argv, false);
                return false;
            }
            strncpy(argv[index], arg_start, arg_len);
            argv[index][arg_len] = '\0';
            index++;
        }
    }

    *argv_out = argv;
    *argc_out = argc;
    return true;
}

/**
 * @brief Free an argv array allocated by prepare_argv_for_run() or prepare_main_module_argv()
 *
 * @param argv Argument array to free
 * @param argc Number of arguments in the array
 */
static void free_argv(char** argv, int argc)
{
    for(int i = 0; i < argc; i++)
    {
        Dmod_FreeEx(argv[i], false);
    }
    Dmod_FreeEx(argv, false);
}

/**
 * @brief Build an argv array for the main module from its name and a space-separated argument string
 *
 * argv[0] is always set to module_name; each whitespace-separated token in args_string becomes
 * one additional argument. args_string may be empty, in which case argc will be 1.
 *
 * @param module_name Module name to use as argv[0]
 * @param args_string Space-separated extra arguments (e.g. DMBOOT_MAIN_MODULE_ARGS_STRING)
 * @param argv_out Pointer to store the allocated argv array
 * @param argc_out Pointer to store the argument count
 *
 * @return true if argv was prepared successfully, false otherwise
 */
static bool prepare_main_module_argv(const char* module_name, const char* args_string, char*** argv_out, int* argc_out)
{
    // Count arguments (argv[0] is always the module name)
    int argc = 1;
    const char* ptr = args_string;
    while(*ptr != '\0')
    {
        while(*ptr == ' ') ptr++;
        if(*ptr != '\0')
        {
            argc++;
            while(*ptr != ' ' && *ptr != '\0') ptr++;
        }
    }

    char** argv = (char**)Dmod_MallocEx(sizeof(char*) * argc, module_name);
    if(argv == NULL)
    {
        return false;
    }

    size_t module_name_len = strlen(module_name);
    argv[0] = (char*)Dmod_MallocEx(module_name_len + 1, module_name);
    if(argv[0] == NULL)
    {
        Dmod_FreeEx(argv, false);
        return false;
    }
    strcpy(argv[0], module_name);

    // Fill remaining argv entries from args_string
    int index = 1;
    ptr = args_string;
    while(*ptr != '\0' && index < argc)
    {
        while(*ptr == ' ') ptr++;
        if(*ptr != '\0')
        {
            const char* arg_start = ptr;
            while(*ptr != ' ' && *ptr != '\0') ptr++;
            size_t arg_len = (size_t)(ptr - arg_start);
            argv[index] = (char*)Dmod_MallocEx(arg_len + 1, module_name);
            if(argv[index] == NULL)
            {
                free_argv(argv, index);
                return false;
            }
            strncpy(argv[index], arg_start, arg_len);
            argv[index][arg_len] = '\0';
            index++;
        }
    }

    *argv_out = argv;
    *argc_out = argc;
    return true;
}

static void start_main_module(Dmod_Context_t* main_ctx)
{
    Dmod_SetLogLevel(Dmod_LogLevel_Info);
    Dmod_ModuleType_t moduleType = Dmod_GetModuleType( main_ctx );
    if( moduleType == Dmod_ModuleType_Library )
    {
        if( !Dmod_Enable( main_ctx, false, NULL ) )
        {
            DMOD_LOG_ERROR("Failed to enable modules library\n");
        }
    }
    else if( moduleType == Dmod_ModuleType_Application )
    {
        const char* moduleName = Dmod_GetName(main_ctx);
        DMOD_LOG_INFO("Main module is an application module, starting: %s\n", moduleName);
        char** argv = NULL;
        int argc = 0;
        if( !prepare_main_module_argv(moduleName, DMBOOT_MAIN_MODULE_ARGS_STRING, &argv, &argc) )
        {
            DMOD_ASSERT_MSG(false, "Failed to prepare arguments for main application module. System halted.");
            return;
        }
        if( Dmod_RunDetached(main_ctx, argc, argv, NULL) == 0 )
        {
            DMOD_ASSERT_MSG(false, "Failed to run main application module. System halted.");
        }
    }
    else
    {
        DMOD_LOG_ERROR("Main module is not an application module\n");
    }
}

static Dmod_Context_t* load_embedded_modules_dmp(void)
{
    Dmod_Context_t* context = NULL;
    void* modules_dmp_start = &__modules_dmp_start;
    void* modules_dmp_end   = &__modules_dmp_end;
    size_t modules_dmp_size = (size_t)((uintptr_t)modules_dmp_end - (uintptr_t)modules_dmp_start);
    if(modules_dmp_size > 0)
    {
        DMOD_LOG_INFO("Loading modules.dmp from ROM: addr=0x%X, size=%u bytes\n", 
                      (uintptr_t)modules_dmp_start, (unsigned int)modules_dmp_size);
        
        context = Dmod_Load(modules_dmp_start, modules_dmp_size);
        if(context == NULL)
        {
            DMOD_LOG_ERROR("Failed to load modules.dmp package\n");
        }
    }
    else
    {
        DMOD_LOG_INFO("No modules.dmp embedded in ROM\n");
    }
    return context;
}

static void setup_embedded_user_data(dmenv_ctx_t dmenv_ctx)
{
    void* user_data_start = &__user_data_start;
    void* user_data_end   = &__user_data_end;
    size_t user_data_size = (size_t)((uintptr_t)user_data_end - (uintptr_t)user_data_start);
    if(user_data_size > 0)
    {
        void* user_data_start = &__user_data_start;
        DMOD_LOG_INFO("User data found in ROM: addr=0x%X, size=%u bytes\n", 
                      (uintptr_t)user_data_start, (unsigned int)user_data_size);
        
        dmenv_seti(dmenv_ctx, "USER_DATA_ADDR", (uint32_t)(uintptr_t)user_data_start);
        dmenv_seti(dmenv_ctx, "USER_DATA_SIZE", (uint32_t)user_data_size);
    }
    else
    {
        DMOD_LOG_INFO("No user_data embedded in ROM\n");
    }
}

static void mount_rom_filesystem(const char* name, void* fs_start, void* fs_end, const char* mount_point)
{
    size_t fs_size = (size_t)((uintptr_t)fs_end - (uintptr_t)fs_start);

    DMOD_LOG_INFO("%s filesystem found in ROM: addr=0x%X, size=%u bytes\n",
                  name, (uintptr_t)fs_start, (unsigned int)fs_size);

    // Mount the dmffs filesystem at the given mount point
    char mount_opts[128];
    Dmod_SnPrintf(mount_opts, sizeof(mount_opts), "flash_addr=0x%X;flash_size=%u",
             (uintptr_t)fs_start, (unsigned int)fs_size);

    if(dmvfs_mount_fs("dmffs", mount_point, mount_opts))
    {
        DMOD_LOG_INFO("%s filesystem mounted at %s/\n", name, mount_point);
    }
    else
    {
        DMOD_LOG_ERROR("Failed to mount %s filesystem at %s/\n", name, mount_point);
    }
}

static void mount_config_filesystem(void)
{
    mount_rom_filesystem("Config", &__config_fs_start, &__config_fs_end, "/cfg");
}

static void mount_eviews_filesystem(void)
{
    // Views of the modules installed to flash, one directory per module
    mount_rom_filesystem("Embedded views", &__eviews_fs_start, &__eviews_fs_end, "/eviews");
}

#define DEVFS_CONFIG_PATH   "/cfg/drivers"

#ifdef DMBOOT_HAS_DEVICE_SECRET
#include "device_secret.h"      /* DMBOOT_DEVICE_SECRET_STRING, made by CMake */
#endif

static void mount_devfs(void)
{
#ifdef DMBOOT_HAS_DEVICE_SECRET
    /* dmdevfs takes the device secret after the first comma of its configuration string
     * and serves it as /dev/devkey; dmvfs passes the string on and keeps no copy */
    if(!dmvfs_mount_fs("dmdevfs", "/dev", DEVFS_CONFIG_PATH "," DMBOOT_DEVICE_SECRET_STRING))
    {
        /* A dmdevfs that does not know the ",<secret>" form takes the whole string as the path
         * and fails: mount it as it was before, without /dev/devkey */
        Dmod_Printf("dmdevfs did not take the device secret (an older dmdevfs?) - mounting /dev without it\n");
        dmvfs_mount_fs("dmdevfs", "/dev", DEVFS_CONFIG_PATH);
    }
#else
    dmvfs_mount_fs("dmdevfs", "/dev", DEVFS_CONFIG_PATH);
#endif
}

static void mount_embedded_filesystems(void)
{
    mount_rom_filesystem("Root", &__root_fs_start, &__root_fs_end, "/");
    mount_config_filesystem();
    mount_eviews_filesystem();
    if((uintptr_t)&__license_fs_end > (uintptr_t)&__license_fs_start)
    {
        mount_rom_filesystem("Licenses", &__license_fs_start, &__license_fs_end, "/lic");
    }
    mount_devfs();
}

static void boot_shell(dmlog_ctx_t ctx)
{
    Dmod_Printf("Entering interactive shell. Type 'help' for commands.\n");

    while(1)
    {
        dmlog_puts(ctx, "$ ");
        while(!dmlog_input_available(ctx))
        {
            dmlog_input_request(ctx, DMLOG_INPUT_REQUEST_FLAG_LINE_MODE);
            delay(1000);
        }
        char input_buffer[128];
        if(dmlog_input_gets(ctx, input_buffer, sizeof(input_buffer)))
        {
            if(strcmp(input_buffer, "help\n") == 0)
            {
                dmlog_puts(ctx, "Available commands:\n");
                dmlog_puts(ctx, "  help                       - Show this help message\n");
                dmlog_puts(ctx, "  version                    - Show DMOD version\n");
                dmlog_puts(ctx, "  load <module_name>         - Load module by name\n");
                dmlog_puts(ctx, "  unload <module_name>       - Unload module by name\n");
                dmlog_puts(ctx, "  run <module_name> args ... - Run application module by name\n");
                dmlog_puts(ctx, "  list                       - List loaded modules\n");
                dmlog_puts(ctx, "  clear                      - Clear the screen\n");
                dmlog_puts(ctx, "  exit                       - Exit the shell\n");
            }
            else if(strcmp(input_buffer, "version\n") == 0)
            {
                dmlog_puts(ctx, "DMOD Version: " DMOD_VERSION_STRING "\n");
            }
            else if(strcmp(input_buffer, "clear\n") == 0)
            {
                dmlog_puts(ctx, "\033[2J\033[H"); // ANSI escape codes to clear terminal
            }
            else if(strncmp(input_buffer, "load", 4) == 0)
            {
                char module_name[64];
                if(!read_module_name_from_input(input_buffer, module_name, sizeof(module_name)))
                {
                    dmlog_puts(ctx, "Usage: load <module_name>\n");
                    continue;
                }
                
                if(Dmod_LoadModuleByName(module_name))
                {
                    dmlog_puts(ctx, "Module loaded successfully.\n");
                }
                else
                {
                    dmlog_puts(ctx, "Failed to load module.\n");
                }
            }
            else if(strncmp(input_buffer, "unload", 6) == 0)
            {
                char module_name[64];
                if(!read_module_name_from_input(input_buffer, module_name, sizeof(module_name)))
                {
                    dmlog_puts(ctx, "Usage: unload <module_name>\n");
                    continue;
                }

                if(Dmod_UnloadModule(module_name, false))
                {
                    dmlog_puts(ctx, "Module unloaded successfully.\n");
                }
                else
                {
                    dmlog_puts(ctx, "Failed to unload module.\n");
                }
            }
            else if(strncmp(input_buffer, "run", 3) == 0)
            {
                if(strlen(input_buffer) <= 4 || input_buffer[3] != ' ')
                {
                    dmlog_puts(ctx, "Usage: run <module_name> args ...\n");
                    continue;
                }
                char module_name[64];
                char** run_argv = NULL;
                int run_argc = 0;
                if(!prepare_argv_for_run(input_buffer, &run_argv, &run_argc, module_name, sizeof(module_name)))
                {
                    dmlog_puts(ctx, "Failed to prepare arguments for run command.\n");
                    continue;
                }

                if(Dmod_RunModule(module_name, run_argc, run_argv) == 0)
                {
                    dmlog_puts(ctx, "Module ran successfully.\n");
                }
                else
                {
                    dmlog_puts(ctx, "Failed to run module.\n");
                }

                free_argv(run_argv, run_argc);

            }
            else if(strncmp(input_buffer, "list", 4) == 0)
            {
                DMOD_LOG_WARN("Listing loaded modules is not implemented yet.\n");
            }
            else if(strcmp(input_buffer, "exit\n") == 0)
            {
                dmlog_puts(ctx, "Exiting shell.\n");
                break;
            }
            else
            {
                Dmod_Printf("Unknown command: %s", input_buffer);
            }
        }
    }
}

/**
 * @brief Initialize a heap over a linker-provided region and name it
 *
 * The resulting context is named via dmheap_set_context_name(), so modules can find
 * it later via dmheap_get_context_by_name(name) even without holding onto the pointer
 * returned here - dmheap_init() adds every context to the default heap list itself.
 *
 * @param start    Start address of the region (e.g. &__heap_start__).
 * @param end      End address of the region (e.g. &__heap_end__).
 * @param name     Name to assign to the resulting heap context.
 * @param required If true, an empty region or a failed dmheap_init() halts the system;
 *                 if false, either case is logged and the function returns NULL.
 *
 * @return Pointer to the initialized heap context, or NULL if it wasn't initialized.
 */
static dmheap_context_t* init_heap(void* start, void* end, const char* name, bool required)
{
    size_t size = (size_t)((uintptr_t)end - (uintptr_t)start);
    if(size == 0)
    {
        if(required)
        {
            DMOD_LOG_ERROR("Region for required %s heap is empty!\n", name);
            while(1);
        }
        DMOD_LOG_INFO("No %s region defined for this target, skipping heap initialization\n", name);
        return NULL;
    }

    dmheap_context_t* heap = dmheap_init(start, size, sizeof(void*));
    if(heap == NULL)
    {
        DMOD_LOG_ERROR("%s heap initialization failed!\n", name);
        if(required)
        {
            while(1);
        }
        return NULL;
    }

    dmheap_set_context_name(heap, name);
    DMOD_LOG_INFO("%s heap initialized: Start=0x%X, Size=%u bytes\n", name, (uintptr_t)start, (unsigned int)size);
    return heap;
}

static Dmod_Context_t* startup_module;
static dmosi_thread_t startup_thread;

/* The thread that takes a crashed process down is started with the scheduler, before any external RAM exists, and its stack is the biggest
 * one of the system. When a heap is added (the driver of the external RAM does it), a new thread is started in its place: its stack is
 * where allocations go first now, and the one in the internal RAM is given back. */
static void on_heap_added(dmheap_context_t* heap, void* arg)
{
    (void)heap;
    (void)arg;

    /* Before the scheduler the supervisor is not there yet: it is started in what is the first choice by then */
    if(!dmosi_is_started())
    {
        return;
    }

    const int result = dmosi_thread_fault_supervisor_restart();
    if(result != 0)
    {
        DMOD_LOG_WARN("The thread that handles faults was not moved to the new heap: %d\n", result);
    }
}

/* What the chip sets up before dmod starts - the interrupt controller and the dispatch of its lines to the modules, the handlers of the
 * exceptions (src/mcu/<series>); a target that needs nothing has no such function */
extern void dmboot_mcu_init(void) __attribute__((weak));

/* What the last run left when it crashed (the targets that keep it have it) */
extern void dmboot_report_last_crash(void) __attribute__((weak));
extern void dmboot_start_watchdog(void) __attribute__((weak));       /* (the targets that have a watchdog for a hang with no exception) */

static void startup_devices(void* arg)
{
    (void)arg;
    if(dmboot_report_last_crash != NULL)
    {
        dmboot_report_last_crash();                 /* (first: what a crash left is not lost if this start does not get far) */
    }
    if(dmboot_start_watchdog != NULL)
    {
        dmboot_start_watchdog();
    }
    mount_embedded_filesystems();
    load_embedded_startup_dmp();
    start_main_module(startup_module);
    dmlog_puts(dmlog_get_default(), "DMOD-Boot started\n");
}

int main(int argc, char** argv)
{
    Dmod_SetLogLevel(Dmod_LogLevel_Info);
    void* logs_start = &__logs_start__;
    void* logs_end = &__logs_end__;
    dmlog_index_t  logs_size = (dmlog_index_t)((uintptr_t)logs_end - (uintptr_t)logs_start);
    
    memset(logs_start, 0, logs_size);

    dmlog_ctx_t ctx = dmlog_create(logs_start, logs_size);
    dmlog_set_as_default(ctx);

    // Initialize the DMA-capable heap (named "dma"), if the target defines one
    init_heap(&__dma_start__, &__dma_end__, DMBOOT_DMA_HEAP_TAGS_STRING, false);

    // Initialize the main heap; a failure here is unrecoverable
    init_heap(&__heap_start__, &__heap_end__, DMBOOT_MAIN_HEAP_TAGS_STRING, true);

    dmenv_ctx_t dmenv_ctx = dmenv_create(NULL);
    if(dmenv_ctx == NULL)
    {
        DMOD_LOG_ERROR("DMEnv initialization failed!\n");
        while(1);
    }
    dmenv_set_root_context(dmenv_ctx);

    if(dmboot_mcu_init != NULL)
    {
        dmboot_mcu_init();
    }
#ifdef __XTENSA__
    // The interrupts of the CPU that nothing took go to the modules (Dmod_IrqAll), like the IRQs of the ARM ports
    extern void dmboot_xtensa_irq_init(int count);
    dmboot_xtensa_irq_init(DMBOOT_IRQ_COUNT);
    // The exceptions of the core: a crash of a process is contained to it (the Cortex-M's vectors do it by themselves)
    extern void dmboot_xtensa_fault_init(void);
    dmboot_xtensa_fault_init();
#ifdef DMBOOT_START_APP_CPU
    // The second core of the chip (src/arch/xtensa/lx7/app_cpu.c)
    extern int dmboot_app_cpu_start(void);
    extern uint32_t dmboot_app_cpu_counter(void);
    int app_cpu_result = dmboot_app_cpu_start();
    DMOD_LOG_INFO("APP CPU: start result %d, counter %u\n", app_cpu_result, (unsigned int)dmboot_app_cpu_counter());
#ifndef DMBOOT_SMP      // (with the SMP kernel the second core waits for the scheduler: it takes no jobs of the tests)
    extern int dmboot_app_cpu_selftest(unsigned int interrupts);
    DMOD_LOG_INFO("APP CPU: self-test (flash code and data, 100 interrupts) result %d\n", dmboot_app_cpu_selftest(100));
    extern int dmboot_app_cpu_critical_test(uint32_t count, uint32_t* lost_locked, uint32_t* lost_unlocked);
    uint32_t lost_locked = 0;
    uint32_t lost_unlocked = 0;
    int critical_result = dmboot_app_cpu_critical_test(200000, &lost_locked, &lost_unlocked);
    DMOD_LOG_INFO("APP CPU: critical sections of two cores, 2 x 200000 increments: result %d, lost with the lock %u, without it %u\n",
                  critical_result, (unsigned int)lost_locked, (unsigned int)lost_unlocked);
#endif
#endif
#endif
    if(!Dmod_Initialize(DMBOOT_IRQ_COUNT, DMBOOT_IRQ_MAX_HANDLERS_PER_IRQ))
    {
        DMOD_LOG_ERROR("DMOD initialization failed!\n");
        while(1);
    }

    if(!dmvfs_init(DMBOOT_MAX_MOUNT_POINTS, DMBOOT_MAX_OPEN_FILES))
    {
        DMOD_LOG_ERROR("VFS initialization failed!\n");
        while(1);
    }

    dmenv_set(dmenv_ctx, "HOSTNAME", DMBOOT_MCU_NAME_STRING);
    dmenv_set(dmenv_ctx, "DMOD_VERSION", DMOD_VERSION_STRING);
    dmenv_set(dmenv_ctx, "DMBOOT_MCU_NAME", DMBOOT_MCU_NAME_STRING);
    dmenv_set(dmenv_ctx, "DMBOOT_MCU_SERIES", DMBOOT_MCU_SERIES_STRING);
    dmenv_set(dmenv_ctx, "DMBOOT_BOARD", DMBOOT_BOARD_STRING);          // (the host scripts find the serial port of the board by these)
    dmenv_set(dmenv_ctx, "DMBOOT_BUILD_ID", DMBOOT_BUILD_ID_STRING);
    dmenv_seti(dmenv_ctx, "DMBOOT_MAX_MOUNT_POINTS", DMBOOT_MAX_MOUNT_POINTS);
    dmenv_set(dmenv_ctx, "DMOD_REPO_DIR", DMOD_REPO_DIR);
    dmenv_set(dmenv_ctx, "DMOD_REPO_PATHS", DMOD_REPO_PATHS);
    dmenv_seti(dmenv_ctx, "DMBOOT_EMULATION", DMBOOT_EMULATION_ENABLED);
    dmenv_set(dmenv_ctx, "DMOD_SHELL", DMBOOT_SHELL_STRING);
    dmenv_set(dmenv_ctx, "PWD", "/");
    // Where the vaults of dmsecrets are, unless a library says otherwise (DMSECRETS_<DOMAIN>_PATH)
    if(DMBOOT_DMSECRETS_PATH_STRING[0] != '\0')
    {
        dmenv_set(dmenv_ctx, "DMSECRETS_PATH", DMBOOT_DMSECRETS_PATH_STRING);
    }

    if(DMBOOT_SPLASH_LOGO_PATH_STRING[0] != '\0')
    {
        // Splash logo the display driver shows as soon as the display is up
        dmenv_set(dmenv_ctx, "SPLASH_LOGO", DMBOOT_SPLASH_LOGO_PATH_STRING);
    }
    
    if(DMBOOT_LANGUAGE_STRING[0] != '\0')
    {
        // The language of the system (the keymap of libinput, ...); user_data below may change it
        dmenv_set(dmenv_ctx, "LANG", DMBOOT_LANGUAGE_STRING);
    }

    // Set user_data environment variables if embedded in ROM
    setup_embedded_user_data(dmenv_ctx);
    
    // Load modules.dmp if embedded in ROM
    Dmod_Context_t* mainModule = load_embedded_modules_dmp();

    /* Device creation may wait for IRQs using RTOS synchronization. Queue the
     * boot worker before starting the scheduler; it mounts /dev and starts
     * applications only after the scheduler is running. The kernel retains the
     * handle; FreeRTOS reclaims the worker's stack after it returns. */
    startup_module = mainModule;
    if(!dmheap_register_heap_added_callback(on_heap_added, NULL))
    {
        DMOD_LOG_WARN("The thread that handles faults stays where it is when a heap is added\n");
    }
#if defined(DMBOOT_SMP) && defined(DMBOOT_SMP_TEST)
    extern void dmboot_smp_test_start(void);
    dmboot_smp_test_start();
#endif
    startup_thread = dmosi_thread_create(startup_devices, NULL, 1, 8192, "boot", NULL);
    DMOD_ASSERT_MSG(startup_thread != NULL, "Cannot create boot initialization task");
    if (startup_thread == NULL) return 1;
    if (!dmosi_init()) {
        dmosi_thread_destroy(startup_thread);
        DMOD_ASSERT_MSG(false, "Cannot start scheduler");
        return 1;
    }
    /* Backends whose init returns while scheduling continues can join here.
     * FreeRTOS normally stays in dmosi_init until the scheduler stops. */
    if (dmosi_is_started()) dmosi_thread_join(startup_thread);
    dmosi_thread_destroy(startup_thread);
    startup_thread = NULL;

    // fallback to interactive shell
    boot_shell(ctx);

    return 0;
}