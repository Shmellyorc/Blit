if exists('b:did_ftplugin')
  finish
endif
let b:did_ftplugin = 1
setlocal commentstring=//\ %s
let &l:formatprg = shellescape(get(g:, 'blit_formatter_path', 'blitfmt')) . ' -'
let b:undo_ftplugin = 'setlocal commentstring< formatprg<'
