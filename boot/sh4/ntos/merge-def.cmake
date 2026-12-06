#
# PROJECT:     ReactOS SH-4 (Sega Dreamcast) port
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Merge the export definitions of the modules in the kernel image
# COPYRIGHT:   Copyright 2026 ReactOS SH-4 port contributors
#
# cmake -DOUTPUT=<file> -DINPUTS=<a.def|b.def...> -P merge-def.cmake
#
# The kernel image holds ntoskrnl, the HAL and the boot video driver, so its
# export table is the union of their .def files. Ordinals are dropped: they
# would collide between the modules.
#

string(REPLACE "|" ";" INPUTS "${INPUTS}")
set(CONTENT "NAME ntoskrnl.exe\nEXPORTS\n")
foreach(INPUT ${INPUTS})
    file(READ "${INPUT}" DEF)
    string(FIND "${DEF}" "EXPORTS\n" START)
    if(START EQUAL -1)
        message(FATAL_ERROR "${INPUT}: no EXPORTS section")
    endif()
    math(EXPR START "${START} + 8")
    string(SUBSTRING "${DEF}" ${START} -1 DEF)
    string(REGEX REPLACE " @[0-9]+" "" DEF "${DEF}")
    string(APPEND CONTENT "${DEF}")
endforeach()
file(WRITE "${OUTPUT}" "${CONTENT}")
