file(READ "${SOURCE}" header)

# Allow a canceled preload to leave through the decoder's normal cleanup
# paths. Keep the original dependency tree untouched.
function(insert_before anchor code)
    set(expected 1)
    if(ARGC GREATER 2)
        set(expected "${ARGV2}")
    endif()
    string(REPLACE "${anchor}" "" stripped "${header}")
    string(LENGTH "${header}" before)
    string(LENGTH "${stripped}" after)
    string(LENGTH "${anchor}" width)
    math(EXPR remaining "${before} - ${expected} * ${width}")
    if(NOT after EQUAL remaining)
        message(FATAL_ERROR "Recheck the image cancellation hooks for this stb_image revision: ${anchor}")
    endif()
    string(REPLACE "${anchor}" "${code}${anchor}" patched "${header}")
    set(header "${patched}" PARENT_SCOPE)
endfunction()

# A PNG from image.save can put the whole image in a single block.
# Also check within long blocks, without an atomic load on every symbol.
insert_before("   char *zout = a->zout;" [=[   unsigned int blit_poll = 0;
]=])
insert_before("      int z = stbi__zhuffman_decode(a, &a->z_length);" [=[      if (++blit_poll == 4096) {
         if (blit_stbi_canceled()) return 0;
         blit_poll = 0;
      }
]=])
insert_before("      final = stbi__zreceive(a,1);" [=[      if (blit_stbi_canceled()) return 0;
]=])
insert_before("      // cur/prior filter buffers alternate" [=[      if ((j & 15) == 0 && blit_stbi_canceled()) {
         all_ok = 0;
         break;
      }
]=])

# JPEG component setup can allocate and clear a large coefficient plane.
insert_before("      // number of effective pixels (e.g. for non-interleaved MCU)" [=[      if (blit_stbi_canceled()) return 0;
]=])

# Check once per block row. The same loop occurs in both single-component
# scans and in the void progressive reconstruction routine. Break from
# the row loop and propagate cancellation at the two call sites below.
insert_before("            for (i=0; i < w; ++i) {" [=[            if (blit_stbi_canceled()) break;
]=] 3)
insert_before("            for (i=0; i < z->img_mcu_x; ++i) {" [=[            if (blit_stbi_canceled()) return 0;
]=] 2)
insert_before("         if (j->marker == STBI__MARKER_none ) {" [=[         if (blit_stbi_canceled()) return 0;
]=])
insert_before("   return got_data;" [=[   if (blit_stbi_canceled()) return 0;
]=])

# The final RGBA allocation is separate from the component buffers.
insert_before("         stbi_uc *out = output + n * z->s->img_x * j;" [=[         if ((j & 15) == 0 && blit_stbi_canceled()) {
            STBI_FREE(output);
            stbi__cleanup_jpeg(z);
            return NULL;
         }
]=])
file(WRITE "${OUTPUT}" "${header}")
