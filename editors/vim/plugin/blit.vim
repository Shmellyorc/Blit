if exists('g:loaded_blit_tools')
  finish
endif
let g:loaded_blit_tools = 1

function! s:ConfigureLanguageServer() abort
  if !exists('*g:LspAddServer') || exists('g:blit_lsp_registered')
    return
  endif
  let l:server = blit#Server(get(g:, 'blit_lsp_path', ''))
  if !empty(l:server)
    call g:LspAddServer([{'name': 'blitls', 'filetype': ['blit'],
          \ 'path': l:server, 'args': ['--stdio'],
          \ 'rootSearch': ['blit.project', 'publish.json', '.git/']}])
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
