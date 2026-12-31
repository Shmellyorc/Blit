# Emscripten 7.0.5 passes the beforeunload callback's memory64 pointer
# straight to UTF8ToString. Even SDL's empty string has a nonzero address.
# Convert only this pointer in the generated player, within JS's exact range.
file(READ "${PLAYER}" script)
set(call "UTF8ToString(confirmationMessage)")
string(FIND "${script}" "${call}" first)
string(FIND "${script}" "${call}" last REVERSE)
if(first LESS 0 OR NOT first EQUAL last)
    message(FATAL_ERROR "Recheck the Emscripten memory64 beforeunload conversion in ${PLAYER}")
endif()
string(REPLACE "${call}" "UTF8ToString(Number(confirmationMessage))" script "${script}")
file(WRITE "${PLAYER}" "${script}")
