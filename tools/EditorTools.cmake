# Record the installed bytes, including any changes made by the install step.
set(sdk "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")
set(manifest "")
foreach(name blit blitls blitdbg blitprof blitfmt)
    set(file "bin/${name}${CMAKE_EXECUTABLE_SUFFIX}")
    file(SHA256 "${sdk}/${file}" digest)
    string(APPEND manifest "${digest}  ${file}\n")
endforeach()
file(WRITE "${sdk}/share/blit/sdk-tools.sha256" "${manifest}")
