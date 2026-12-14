set nocompatible
let &runtimepath = $BLIT_EDITOR_REPO . '/editors/vim,' . $BLIT_VIM_LSP . ',' . &runtimepath
let g:blit_lsp_path = $BLIT_EDITOR_SDK . '/blitls'
let g:blit_formatter_path = $BLIT_EDITOR_SDK . '/blitfmt'
filetype plugin on
runtime plugin/lsp.vim
runtime plugin/blit.vim
call g:LspEnable()
edit main.bl
call assert_equal('blit', &filetype)
for i in range(0, 100)
  if g:LspServerReady()
    break
  endif
  sleep 20m
endfor
call assert_true(g:LspServerReady(), 'Blit language server did not initialize')
call cursor(2, 17)
LspGotoDefinition
for i in range(0, 100)
  if expand('%:t') ==# 'library.bl'
    break
  endif
  sleep 20m
endfor
call assert_equal('library.bl', expand('%:t'))
call assert_equal(1, line('.'))
if !empty(v:errors)
  call writefile(v:errors, '/dev/stderr', 'a')
  cquit 1
endif
call writefile(['Blit Vim language integration verified'], '/dev/stdout', 'a')
qa!
