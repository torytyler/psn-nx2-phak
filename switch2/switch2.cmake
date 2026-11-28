# Nintendo Switch 2 (kaiHEN + libounce + OunceVK) cross toolchain.
#
#   cmake -S <dir> -B build -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=switch2/switch2.cmake \
#         -DDEVKITPRO=C:/msys64/opt/devkitpro
#
# Works with any CMake on Windows, Linux, and macOS through devkitPro's
# devkitA64 + libounce tree (devkitPro's own Switch2.cmake aborts on
# CMAKE_HOST_WIN32).

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_VERSION 1)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# --- devkitPro root ---------------------------------------------------------
if(NOT DEVKITPRO)
    if(DEFINED ENV{DEVKITPRO})
        set(DEVKITPRO "$ENV{DEVKITPRO}")
    elseif(EXISTS "C:/msys64/opt/devkitpro")
        set(DEVKITPRO "C:/msys64/opt/devkitpro")
    else()
        set(DEVKITPRO "/opt/devkitpro")
    endif()
endif()
file(TO_CMAKE_PATH "${DEVKITPRO}" DEVKITPRO)
set(ENV{DEVKITPRO} "${DEVKITPRO}")

set(OUNCE_LIBOUNCE "${DEVKITPRO}/libounce" CACHE PATH "libounce root")
set(OUNCE_PORTLIBS "${DEVKITPRO}/portlibs/switch2" CACHE PATH "Switch 2 portlibs")
set(DKP_PORTLIBS "${DEVKITPRO}/portlibs/switch" CACHE PATH "Switch 1 portlibs")

if(NOT EXISTS "${OUNCE_LIBOUNCE}/switch.specs")
    message(FATAL_ERROR
        "libounce not found under ${DEVKITPRO} (missing ${OUNCE_LIBOUNCE}/switch.specs). "
        "Install the Switch 2 devkit: https://github.com/ouncebrew/ounce-devkit")
endif()

# --- compiler ---------------------------------------------------------------
set(_DKP_BIN "${DEVKITPRO}/devkitA64/bin")
foreach(_tool gcc g++ ar ranlib nm objcopy strip)
    find_program(OUNCE_${_tool}
        NAMES "aarch64-none-elf-${_tool}" "aarch64-none-elf-${_tool}.exe"
        HINTS "${_DKP_BIN}" NO_DEFAULT_PATH)
    if(NOT OUNCE_${_tool})
        message(FATAL_ERROR "aarch64-none-elf-${_tool} not found in ${_DKP_BIN}")
    endif()
endforeach()

set(CMAKE_C_COMPILER   "${OUNCE_gcc}")
set(CMAKE_CXX_COMPILER "${OUNCE_g++}")
set(CMAKE_ASM_COMPILER "${OUNCE_gcc}")
set(CMAKE_AR           "${OUNCE_ar}"     CACHE FILEPATH "")
set(CMAKE_RANLIB       "${OUNCE_ranlib}" CACHE FILEPATH "")
set(CMAKE_NM           "${OUNCE_nm}"     CACHE FILEPATH "")
set(CMAKE_OBJCOPY      "${OUNCE_objcopy}" CACHE FILEPATH "")
set(CMAKE_STRIP        "${OUNCE_strip}"  CACHE FILEPATH "")
set(CMAKE_C_COMPILER_AR     "${OUNCE_ar}")
set(CMAKE_C_COMPILER_RANLIB "${OUNCE_ranlib}")
set(CMAKE_CXX_COMPILER_AR     "${OUNCE_ar}")
set(CMAKE_CXX_COMPILER_RANLIB "${OUNCE_ranlib}")

# --- flags ------------------------------------------------------------------
set(SWITCH2_CPU "-mcpu=cortex-a78c+crypto" CACHE STRING "Switch 2 -mcpu value")
set(SWITCH2_ARCH_FLAGS "${SWITCH2_CPU} -mtp=soft -fPIE" CACHE STRING "")
set(SWITCH2_DEFINES "-D__SWITCH__ -D__SWITCH2__" CACHE STRING "")

set(CMAKE_C_FLAGS_INIT   "-ffunction-sections -fdata-sections ${SWITCH2_ARCH_FLAGS} ${SWITCH2_DEFINES}")
set(CMAKE_CXX_FLAGS_INIT "-ffunction-sections -fdata-sections ${SWITCH2_ARCH_FLAGS} ${SWITCH2_DEFINES}")
set(CMAKE_ASM_FLAGS_INIT "${SWITCH2_ARCH_FLAGS}")

set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-specs=${OUNCE_LIBOUNCE}/switch.specs ${SWITCH2_ARCH_FLAGS} -Wl,--gc-sections")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${CMAKE_EXE_LINKER_FLAGS_INIT}")

set(CMAKE_DL_LIBS "")

set(_OUNCE_INCLUDES
    "-I${OUNCE_PORTLIBS}/include -I${DKP_PORTLIBS}/include -I${DKP_PORTLIBS}/include/SDL2 -isystem ${OUNCE_LIBOUNCE}/include")
set(CMAKE_C_FLAGS_INIT   "${CMAKE_C_FLAGS_INIT} ${_OUNCE_INCLUDES}")
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_CXX_FLAGS_INIT} ${_OUNCE_INCLUDES}")

set(CMAKE_EXE_LINKER_FLAGS_INIT
    "${CMAKE_EXE_LINKER_FLAGS_INIT} -L${OUNCE_PORTLIBS}/lib -L${DKP_PORTLIBS}/lib -L${OUNCE_LIBOUNCE}/lib")

find_program(OUNCE_ELF2NRO   NAMES elf2nro   HINTS "${DEVKITPRO}/tools/bin")
find_program(OUNCE_NACPTOOL  NAMES nacptool  HINTS "${DEVKITPRO}/tools/bin")
find_program(OUNCE_BUILD_PFS0 NAMES build_pfs0 HINTS "${DEVKITPRO}/tools/bin")
find_program(OUNCE_NPDMTOOL  NAMES npdmtool  HINTS "${DEVKITPRO}/tools/bin")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
