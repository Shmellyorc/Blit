set nocompatible
let &runtimepath = $BLIT_EDITOR_REPO . '/editors/vim,' . $BLIT_VIM_LSP . ',' . &runtimepath
function! s:Wait(Ready) abort
  for i in range(150)
    if a:Ready()
      return
    endif
    sleep 20m
  endfor
  call assert_report('Timed out waiting for BlitLS')
endfunction

filetype plugin on
runtime plugin/lsp.vim
call g:LspOptionsSet({'autoComplete': v:false, 'omniComplete': v:true, 'hoverInPreview': v:true})
runtime plugin/blit.vim
let s:server = resolve($BLIT_EDITOR_SDK . '/blitls')
call assert_equal(s:server, blit#Server(''))
call assert_equal(s:server, blit#Server(s:server))
call assert_equal('', blit#Server(s:server . '-missing'))
call assert_equal(resolve($BLIT_EDITOR_SDK . '/blitfmt'), blit#Companion(s:server, 'blitfmt'))
call g:LspEnable()
edit main.bl
call assert_equal('blit', &filetype)
call s:Wait({-> g:LspServerReady()})
call assert_true(g:LspServerReady(), 'Blit language server did not initialize')
call cursor(2, 17)
LspHover
call s:Wait({-> bufexists('LspHover')})
call assert_match('score', join(getbufline('LspHover', 1, '$')))
pclose
call cursor(2, 16)
call assert_equal(15, g:LspOmniFunc(1, ''))
call s:Wait({-> !g:LspOmniCompletePending()})
call assert_true(index(map(g:LspOmniFunc(0, ''), 'v:val.word'), 'score') >= 0)
call cursor(2, 17)
LspGotoDefinition
call s:Wait({-> expand('%:t') ==# 'library.bl'})
call assert_equal('library.bl', expand('%:t'))
call assert_equal(1, line('.'))
edit main.bl
let s:original = getline(1, '$')
call setline(2, 'value:=rules.score(5)')
call listener_flush()
LspFormat
call s:Wait({-> getline(2) ==# 'value := rules.score(5)'})
call assert_equal('value := rules.score(5)', getline(2))
let s:broken = ['fn work(pos : vec2)', '    if true then']
call extend(s:broken, repeat(['    print(unknown)', '    print(1))'], 125))
call extend(s:broken, ['    point := pos', '    print(point.x)', '    math.floor()'])
call setline(1, s:broken)
call listener_flush()
call s:Wait({-> lsp#lsp#ErrorCount().Error > 0})
call assert_true(lsp#lsp#ErrorCount().Error > 0)
call cursor(line('$') - 1, 17)
call assert_equal(16, g:LspOmniFunc(1, ''))
call s:Wait({-> !g:LspOmniCompletePending()})
call assert_true(index(map(g:LspOmniFunc(0, ''), 'v:val.word'), 'x') >= 0)
call cursor(line('$'), 16)
LspCodeAction Import math
call s:Wait({-> getline(1) ==# 'import math'})
call assert_equal('import math', getline(1))
call assert_equal(s:broken, getline(2, '$'))
call setline(1, s:original)
call deletebufline('%', len(s:original) + 1, '$')
call listener_flush()
call s:Wait({-> lsp#lsp#ErrorCount().Error == 0})

enew!
setfiletype blit
let s:partial = ['fn broken(', 'unrelated := 3', 'print("hello")']
call setline(1, s:partial)
normal! gggqG
call assert_equal(s:partial, getline(1, '$'))
call setline(2, 'unrelated:=3')
normal! 2Ggqq
call assert_equal('unrelated := 3', getline(2))
call assert_equal(s:partial[0], getline(1))
call assert_equal(s:partial[2], getline(3))
enew!
call setline(1, ['region "Group" then', '    region := 1', 'endregion', 'endregion := 2'])
setfiletype blit
syntax on
call assert_equal('blitControl', synIDattr(synID(1, 1, 1), 'name'))
call assert_equal('', synIDattr(synID(2, 5, 1), 'name'))
call assert_equal('blitControl', synIDattr(synID(3, 1, 1), 'name'))
call assert_equal('', synIDattr(synID(4, 1, 1), 'name'))
if !empty(v:errors)
  call writefile(v:errors, '/dev/stderr', 'a')
  cquit 1
endif
call writefile(['Blit Vim language integration verified'], '/dev/stdout', 'a')
qa!
