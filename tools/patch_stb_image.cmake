file(READ "${SOURCE}" header)

# Allow a canceled preload to leave through the decoder's normal cleanup
# paths. Keep the original dependency tree untouched.
function(insert_before anchor code)
    string(FIND "${header}" "${anchor}" first)
    string(FIND "${header}" "${anchor}" last REVERSE)
    if(first EQUAL -1 OR NOT first EQUAL last)
        message(FATAL_ERROR "Recheck the PNG cancellation hooks for this stb_image revision")
    endif()
    string(REPLACE "${anchor}" "${code}${anchor}" patched "${header}")
    set(header "${patched}" PARENT_SCOPE)
endfunction()

# A PNG from image.save can put the whole image in a single block.
# Also check within long blocks, without an atomic load on every symbol.
insert_before("   char *zout = a->zout;" [=[   unsigned int blit_poll = 0;
]=])
insert_before("      int z = stbi__zhuffman_decode(a, &a->z_length);" [=[      if (++blit_poll == 4096) {
         if (blit_png_canceled()) return 0;
         blit_poll = 0;
      }
]=])
insert_before("      final = stbi__zreceive(a,1);" [=[      if (blit_png_canceled()) return 0;
]=])
insert_before("      // cur/prior filter buffers alternate" [=[      if ((j & 15) == 0 && blit_png_canceled()) {
         all_ok = 0;
         break;
      }
]=])
file(WRITE "${OUTPUT}" "${header}")
