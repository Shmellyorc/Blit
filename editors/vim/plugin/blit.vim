if exists('g:loaded_blit_tools')
  finish
endif
let g:loaded_blit_tools = 1

function! s:ConfigureLanguageServer() abort
  if !exists('*g:LspAddServer') || exists('g:blit_lsp_registered')
    return
  endif
  let l:server = get(g:, 'blit_lsp_path', 'blitls')
  if executable(l:server)
    call g:LspAddServer([{'name': 'blitls', 'filetype': ['blit'],
          \ 'path': l:server, 'args': ['--stdio']}])
    let g:blit_lsp_registered = 1
  endif
endfunction

if !has('nvim')
  augroup BlitLanguageServer
    autocmd!
    autocmd User LspSetup call s:ConfigureLanguageServer()
  augroup END
  call s:ConfigureLanguageServer()
endif
