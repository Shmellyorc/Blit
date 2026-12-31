if exists('b:current_syntax')
  finish
endif

syntax keyword blitControl if then else end switch case for in reverse step break continue return
syntax keyword blitControl try catch throw defer await import export as using
syntax match blitControl /\%(\k\|\.\)\@<!region\>\ze[ \t]*"/
syntax match blitControl /^\s*\zsendregion\ze\s*\%(\/\/.*\)\?$/
syntax keyword blitDeclaration const fn signal enum dict
syntax keyword blitConstant true false nil
syntax keyword blitType any void bool number byte short int float string array vec2 rect color
syntax keyword blitOperator not and or
syntax match blitReceiver /(\s*\h\w*\s*:\s*\h\w*\%(\s*\.\s*\h\w*\)\?\s*)\ze\s*\<fn\>/ contains=blitReceiverName,blitReceiverType
syntax match blitReceiverName /(\s*\zs\h\w*\ze\s*:/ contained
syntax match blitReceiverType /:\s*\zs\h\w*\%(\s*\.\s*\h\w*\)\?\ze\s*)/ contained
syntax match blitColor /#\x\{8}\>\|#\x\{6}\>/
syntax match blitNumber /\<\%(0[xX]\x\+\|0[bB][01]\+\|\d\+\%(\.\d\+\)\?\%([eE][+-]\?\d\+\)\?\)\>/
syntax match blitComment /\/\/.*$/
syntax region blitString start=/"/ skip=/\\./ end=/"/ oneline contains=blitEscape,blitInterpolation
syntax match blitEscape /\\./ contained
syntax region blitInterpolation start=/{/ end=/}/ contained contains=blitControl,blitString,blitNumber,blitOperator

highlight default link blitControl Statement
highlight default link blitDeclaration Keyword
highlight default link blitConstant Boolean
highlight default link blitType Type
highlight default link blitReceiverName Identifier
highlight default link blitReceiverType Type
highlight default link blitOperator Operator
highlight default link blitColor Constant
highlight default link blitNumber Number
highlight default link blitComment Comment
highlight default link blitString String
highlight default link blitEscape SpecialChar
highlight default link blitInterpolation Special

let b:current_syntax = 'blit'
