# This script sets up ROM filesystems using dmffs and integrates them into the build
# It checks for the required tools, creates the dmffs images, and embeds them into the firmware:
#   - an empty directory -> section .embedded.root_fs, mounted at /
#   - DMBOOT_CONFIG_DIR -> section .embedded.config_fs, mounted at /cfg/
#   - DMBOOT_EVIEWS_DIR -> section .embedded.eviews_fs, mounted at /eviews/
#   - DMBOOT_LICENSE_DIR -> section .embedded.license_fs, mounted at /lic/ (opt-in)

# Find make_dmffs tool (sets MAKE_DMFFS_COMMAND)
function(dmboot_find_make_dmffs)
    if(MAKE_DMFFS_COMMAND)
        return()
    endif()

    # First check if DMOD_DMF_DIR environment variable is set
    if(DEFINED ENV{DMOD_DMF_DIR})
        set(MAKE_DMFFS_MODULE "$ENV{DMOD_DMF_DIR}/make_dmffs.dmf")
        if(EXISTS "${MAKE_DMFFS_MODULE}")
            message(STATUS "Found make_dmffs.dmf at: ${MAKE_DMFFS_MODULE}")
        else()
            message(WARNING "DMOD_DMF_DIR is set but make_dmffs.dmf not found at: ${MAKE_DMFFS_MODULE}")
            set(MAKE_DMFFS_MODULE "")
        endif()
    endif()

    # If not found, try to use make_dmffs directly from PATH
    if(NOT MAKE_DMFFS_MODULE)
        find_program(DMOD_LOADER dmod_loader)
        if(DMOD_LOADER)
            message(STATUS "Found dmod_loader, will attempt to use make_dmffs module")
            set(MAKE_DMFFS_COMMAND "${DMOD_LOADER}" "make_dmffs.dmf" "--args" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "Could not find make_dmffs tool. Please install it or set DMOD_DMF_DIR environment variable")
        endif()
    else()
        find_program(DMOD_LOADER dmod_loader)
        if(DMOD_LOADER)
            set(MAKE_DMFFS_COMMAND "${DMOD_LOADER}" "${MAKE_DMFFS_MODULE}" "--args" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "Could not find dmod_loader executable")
        endif()
    endif()
endfunction()

#
# Create a dmffs image from a directory and embed it into a ROM section
#
# Usage:
#   dmboot_embed_dmffs(<name> <source_dir> <section> <out_object_var> [<file>...])
#
# <name>     base name of the generated files (<build>/<name>.dmffs, <build>/__<name>.o)
#            and of the generate_<name> target
# <section>  linker section the image is placed in (see linker/common.ld)
# <file>...  files the build itself puts into <source_dir> (the image is
#            rebuilt when they change)
# STRIP      (among the files) the comments and empty lines of *.ini and *.rules are
#            dropped from the image (scripts/strip_comments.cmake); <source_dir> stays as it is
#
function(dmboot_embed_dmffs name sourceDir section outObjectVar)
    file(MAKE_DIRECTORY "${sourceDir}")
    dmboot_find_make_dmffs()

    set(imageSource "${sourceDir}")
    set(stripCommand)
    if("STRIP" IN_LIST ARGN)
        list(REMOVE_ITEM ARGN STRIP)
        set(imageSource "${CMAKE_BINARY_DIR}/${name}_stripped")
        set(stripCommand COMMAND ${CMAKE_COMMAND} -DSRC=${sourceDir} -DDST=${imageSource}
            -P "${CMAKE_SOURCE_DIR}/scripts/strip_comments.cmake")
    endif()

    set(FS_IMAGE "${CMAKE_BINARY_DIR}/${name}.dmffs")
    set(FS_OBJECT "${CMAKE_BINARY_DIR}/__${name}.o")

    # The images depend on the download marker: dmf-get drops files into the
    # existing subdirectories, which leaves the directory's own mtime untouched,
    # so a directory-only dependency silently ships a stale image.
    add_custom_command(
        OUTPUT "${FS_IMAGE}"
        ${stripCommand}
        COMMAND ${MAKE_DMFFS_COMMAND} "${imageSource}" "${FS_IMAGE}"
        DEPENDS "${sourceDir}" "${DMBOOT_MODULES_MARKER_FILE}" download_modules ${ARGN}
        COMMENT "Creating ${name} filesystem image from ${sourceDir}"
        VERBATIM
    )

    add_custom_target(generate_${name}
        DEPENDS "${FS_IMAGE}"
    )

    add_custom_command(
        OUTPUT "${FS_OBJECT}"
        COMMAND ${CMAKE_COMMAND}
            -DINPUT=${FS_IMAGE}
            -DOUTPUT=${FS_OBJECT}
            -DSECTION=${section}
            -DCOMPILER=${CMAKE_C_COMPILER}
            "-DFLAGS=${CMAKE_ASM_FLAGS}"
            -P ${CMAKE_SOURCE_DIR}/scripts/embed_object.cmake
        DEPENDS "${FS_IMAGE}" ${CMAKE_SOURCE_DIR}/scripts/embed_object.cmake
        COMMENT "Embedding ${name} filesystem into section ${section}"
        VERBATIM
    )

    set(${outObjectVar} "${FS_OBJECT}" PARENT_SCOPE)
    message(STATUS "${name} filesystem will be embedded from: ${sourceDir}")
endfunction()

# Root filesystem (/) - read-only and (almost) empty: the mount points are made by dmvfs, and what is written to without
# a medium goes to /tmp (dmramfs, mounted by the tmp unit, configs/common/services/tmp.ini). /mnt has to be there:
# automount makes the directories of the volumes in it, and nothing can make /mnt itself. It is what the data sector of
# the bank is going to be.
set(DMBOOT_ROOT_DIR "${CMAKE_BINARY_DIR}/root")
file(MAKE_DIRECTORY "${DMBOOT_ROOT_DIR}/mnt")
dmboot_embed_dmffs(root_fs "${DMBOOT_ROOT_DIR}" .embedded.root_fs ROOT_FS_OBJECT)

# Config filesystem (/cfg/) - the configuration of the flash modules; the sdcard and ext modules bring theirs to the
# card and /ext (<mount point>/cfg, see modules/CMakeLists.txt)
if(DMBOOT_CONFIG_DIR)
    message(STATUS "Config directory specified: ${DMBOOT_CONFIG_DIR}")
    set(configFsOptions)
    if(DMBOOT_STRIP_CONFIG_COMMENTS)
        set(configFsOptions STRIP)
    endif()
    dmboot_embed_dmffs(config_fs "${DMBOOT_CONFIG_DIR}" .embedded.config_fs CONFIG_FS_OBJECT ${configFsOptions} ${DMBOOT_BOARD_CONFIG_FILES})
    set(CONFIG_FS_IMAGE "${CMAKE_BINARY_DIR}/config_fs.dmffs")
else()
    message(STATUS "No config directory specified (DMBOOT_CONFIG_DIR not set)")
endif()

# Embedded views filesystem (/eviews/) - views of the modules installed to flash,
# one subdirectory per module (created by dmf-get --views-dir)
if(DMBOOT_EVIEWS_DIR)
    message(STATUS "Embedded views directory specified: ${DMBOOT_EVIEWS_DIR}")
    # The splash logo (scripts/splash.cmake) is built into it too
    dmboot_embed_dmffs(eviews_fs "${DMBOOT_EVIEWS_DIR}" .embedded.eviews_fs EVIEWS_FS_OBJECT ${DMBOOT_SPLASH_LOGO_FILE})
    set(EVIEWS_FS_IMAGE "${CMAKE_BINARY_DIR}/eviews_fs.dmffs")
else()
    message(STATUS "No embedded views directory specified (DMBOOT_EVIEWS_DIR not set)")
endif()

# Licenses remain on the host by default; embedding them consumes flash space.
if(DMBOOT_EMBED_LICENSES AND DMBOOT_LICENSE_DIR)
    dmboot_embed_dmffs(license_fs "${DMBOOT_LICENSE_DIR}" .embedded.license_fs LICENSE_FS_OBJECT)
    set(LICENSE_FS_IMAGE "${CMAKE_BINARY_DIR}/license_fs.dmffs")
endif()
