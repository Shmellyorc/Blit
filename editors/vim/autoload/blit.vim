" The SDK installs this file in share/blit/editors/vim/autoload.
let s:prefix = fnamemodify(resolve(expand('<sfile>:p')), ':h:h:h:h:h:h')
let s:suffix = has('win32') ? '.exe' : ''

function! s:Executable(name) abort
  let l:path = exepath(a:name)
  return empty(l:path) ? '' : resolve(l:path)
endfunction

function! s:Version(path) abort
  let l:version = fnamemodify(a:path, ':h:h') . '/share/blit/sdk-version.txt'
  return filereadable(l:version) ? get(readfile(l:version, '', 1), 0, 'invalid') : ''
endfunction

function! blit#Server(override) abort
  if !empty(a:override)
    let l:path = s:Executable(a:override)
    let l:version = empty(l:path) ? '' : s:Version(l:path)
    return empty(l:version) || l:version =~# '^0\.4\.\d\+$' ? l:path : ''
  endif
  let l:dirs = []
  if filereadable(s:prefix . '/share/blit/sdk-version.txt')
    call add(l:dirs, s:prefix . '/bin')
  endif
  " Ignore relative search entries so opening a project cannot select its tools.
  for l:dir in split($PATH, has('win32') ? ';' : ':')
    let l:dir = substitute(l:dir, '^"\(.*\)"$', '\1', '')
    if l:dir =~# '^/' || l:dir =~? '^\a:[/\\]'
      call add(l:dirs, l:dir)
    endif
  endfor
  if has('win32')
    for l:base in [$LOCALAPPDATA, $ProgramFiles]
      if !empty(l:base)
        call add(l:dirs, l:base . '/Blit/bin')
      endif
    endfor
  else
    call extend(l:dirs, [expand('~') . '/.local/blit/bin', '/opt/blit/bin', '/usr/local/blit/bin', '/usr/local/bin'])
    if has('mac') || has('macunix')
      call add(l:dirs, '/opt/homebrew/bin')
    endif
  endif
  let l:fallback = ''
  for l:dir in l:dirs
    let l:path = s:Executable(l:dir . '/blitls' . s:suffix)
    if empty(l:path)
      continue
    endif
    let l:version = s:Version(l:path)
    if l:version =~# '^0\.4\.\d\+$'
      return l:path
    elseif empty(l:version) && empty(l:fallback)
      let l:fallback = l:path
    endif
  endfor
  return l:fallback
endfunction

function! blit#Companion(server, tool) abort
  if empty(a:server)
    return ''
  endif
  let l:bin = fnamemodify(a:server, ':h')
  let l:tool = s:Executable(l:bin . '/' . a:tool . s:suffix)
  return fnamemodify(l:tool, ':h') ==# l:bin ? l:tool : ''
endfunction

function! blit#Format() abort
  if mode() =~# '^[iR]'
    return 1
  endif
  let l:formatter = get(g:, 'blit_formatter_path', '')
  if empty(l:formatter)
    let l:server = exists('b:blit_language_server') ? b:blit_language_server : blit#Server(get(g:, 'blit_lsp_path', ''))
    let l:formatter = blit#Companion(l:server, 'blitfmt')
  endif
  if empty(l:formatter) || !executable(l:formatter)
    echomsg 'Blit: set g:blit_formatter_path to the blitfmt executable'
    return 0
  endif

  " A failing formatprg filter replaces the selection with its error output.
  let l:last = v:lnum + v:count - 1
  let l:original = getline(v:lnum, l:last)
  let l:lines = systemlist(shellescape(l:formatter) . ' -', join(l:original, "\n") . "\n")
  if v:shell_error
    echomsg 'Blit: ' . get(l:lines, 0, 'formatting failed')
    return 0
  endif
  if empty(l:lines) || l:lines ==# l:original
    return 0
  endif
  let l:common = min([len(l:lines), len(l:original)])
  call setline(v:lnum, l:lines[: l:common - 1])
  if len(l:lines) > l:common
    call append(l:last, l:lines[l:common :])
  elseif len(l:lines) < len(l:original)
    call deletebufline('%', v:lnum + l:common, l:last)
  endif
  return 0
endfunction
