set nocompatible
let &runtimepath = $BLIT_EDITOR_REPO . '/editors/vim,' . $BLIT_VIMSPECTOR . ',' . &runtimepath
filetype plugin on
runtime plugin/vimspector.vim
edit main.bl
call assert_equal('blit', &filetype)
let g:blit_debug_end = 0
autocmd User VimspectorDebugEnded let g:blit_debug_end = 1
call vimspector#LaunchWithSettings({'configuration': 'Debug current Blit script'})
let s:console_ok = 0
for i in range(0, 150)
  for info in getbufinfo()
    if info.name =~# 'vimspector\.Console\[' && index(getbufline(info.bufnr, 1, '$'), '10') >= 0
      let s:console_ok = 1
    endif
  endfor
  if s:console_ok
    break
  endif
  sleep 30m
endfor
call assert_true(s:console_ok, 'Blit debug output did not arrive')
VimspectorReset
for i in range(0, 100)
  if g:blit_debug_end
    break
  endif
  sleep 30m
endfor
call assert_true(g:blit_debug_end, 'Vimspector did not reset the debug session')
if !empty(v:errors)
  call writefile(v:errors, '/dev/stderr', 'a')
  cquit 1
endif
call writefile(['Blit Vimspector debug integration verified'], '/dev/stdout', 'a')
qa!
