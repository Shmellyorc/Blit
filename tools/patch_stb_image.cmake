file(READ "${SOURCE}" header)

# Allow a canceled preload to leave through the decoder's normal cleanup
# paths. Keep the original dependency tree untouched.
function(replace_checked anchor code)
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
        message(FATAL_ERROR "Recheck the image decoder hooks for this stb_image revision: ${anchor}")
    endif()
    string(REPLACE "${anchor}" "${code}" patched "${header}")
    set(header "${patched}" PARENT_SCOPE)
endfunction()

function(insert_before anchor code)
    replace_checked("${anchor}" "${code}${anchor}" ${ARGN})
    set(header "${header}" PARENT_SCOPE)
endfunction()

# A PNG from image.save can put the whole image in a single block.
# Also check within long blocks, without an atomic load on every symbol.
insert_before("   char *zout = a->zout;" [=[   unsigned int blit_poll = 0;
]=])
insert_before("      int z = stbi__zhuffman_decode(a, &a->z_length);" [=[      if (++blit_poll == 4096) {
         if (blit_image_decode_canceled()) return 0;
         blit_poll = 0;
      }
]=])
insert_before("      final = stbi__zreceive(a,1);" [=[      if (blit_image_decode_canceled()) return 0;
]=])
insert_before("      // cur/prior filter buffers alternate" [=[      if ((j & 15) == 0 && blit_image_decode_canceled()) {
         all_ok = 0;
         break;
      }
]=])

# JPEG component setup can allocate and clear a large coefficient plane.
insert_before("      // number of effective pixels (e.g. for non-interleaved MCU)" [=[      if (blit_image_decode_canceled()) return 0;
]=])

# Check once per block row. The same loop occurs in both single-component
# scans and in the void progressive reconstruction routine. Break from
# the row loop and propagate cancellation at the two call sites below.
insert_before("            for (i=0; i < w; ++i) {" [=[            if (blit_image_decode_canceled()) break;
]=] 3)
insert_before("            for (i=0; i < z->img_mcu_x; ++i) {" [=[            if (blit_image_decode_canceled()) return 0;
]=] 2)
insert_before("         if (j->marker == STBI__MARKER_none ) {" [=[         if (blit_image_decode_canceled()) return 0;
]=])
insert_before("   return got_data;" [=[   if (blit_image_decode_canceled()) return 0;
]=])

# The final RGBA allocation is separate from the component buffers.
insert_before("         stbi_uc *out = output + n * z->s->img_x * j;" [=[         if ((j & 15) == 0 && blit_image_decode_canceled()) {
            STBI_FREE(output);
            stbi__cleanup_jpeg(z);
            return NULL;
         }
]=])

# Windows BMP stores the row order in the sign of the height. Normalize
# it once for both the info and load paths. Unsigned subtraction also
# leaves INT_MIN outside the accepted range, before any signed abs().
insert_before("   int bpp, offset, hsz;" [=[   int blit_top_down;
   stbi__uint32 blit_colors;
]=])
insert_before("   if (stbi__get16le(s) != 1) return stbi__errpuc(\"bad BMP\"" [=[   info->blit_top_down = hsz != 12 && s->img_y > 0x7fffffffu;
   if (info->blit_top_down) s->img_y = 0u - s->img_y;
   info->blit_colors = 0;
]=])
replace_checked("stbi__get32le(s); // discard colorsused" "info->blit_colors = stbi__get32le(s);")
# A gap before the pixels is not part of the color table.
insert_before("   if (psize == 0) {" [=[   if (info.bpp == 1 || info.bpp == 4 || info.bpp == 8) {
      unsigned int colors = info.blit_colors ? info.blit_colors : 1u << info.bpp;
      if (colors < (unsigned int)psize) psize = (int)colors;
   }
]=])
# Palette entries already contain opaque alpha. Validate the index
# and copy the complete entry for RGBA output.
foreach(index IN ITEMS color v)
    set(count 1)
    if(index STREQUAL "v")
        set(count 2)
    endif()
    replace_checked("out[z++] = pal[${index}][0];
               out[z++] = pal[${index}][1];
               out[z++] = pal[${index}][2];
               if (target == 4) out[z++] = 255;"
        "if (${index} >= psize) { STBI_FREE(out); return stbi__errpuc(\"bad palette\", \"Corrupt BMP\"); }
               if (target == 4) memcpy(out + z, pal[${index}], 4);
               else memcpy(out + z, pal[${index}], 3);
               z += target;" ${count})
endforeach()

# All three BMP loops own a single output buffer. Poll between groups
# of rows and on both sides of the bottom-up flip.
set(bmp_row "for (j=0; j < (int) s->img_y; ++j) {")
replace_checked("${bmp_row}" [=[for (j=0; j < (int) s->img_y; ++j) {
            if ((j & 15) == 0 && blit_image_decode_canceled()) { STBI_FREE(out); return NULL; }]=] 3)
insert_before("   if (flip_vertically)" [=[   if (blit_image_decode_canceled()) { STBI_FREE(out); return NULL; }
   if (info.blit_top_down) flip_vertically = 0;
]=])
insert_before("   if (req_comp && req_comp != target) {" [=[   if (blit_image_decode_canceled()) { STBI_FREE(out); return NULL; }
]=])

# Read a packed channel word with one bounds check instead of up to
# four byte reads. Preserve the decoder's handling of packed masks.
replace_checked("stbi__uint32 v = (bpp == 16 ? (stbi__uint32) stbi__get16le(s) : stbi__get32le(s));" [=[stbi__uint32 v;
               if (s->img_buffer_end - s->img_buffer < bpp / 8) { STBI_FREE(out); return stbi__errpuc("short row", "Corrupt BMP"); }
               v = s->img_buffer[0] | (s->img_buffer[1] << 8);
               if (bpp == 32) v |= (s->img_buffer[2] << 16) | ((stbi__uint32)s->img_buffer[3] << 24);
               s->img_buffer += bpp / 8;]=])

file(WRITE "${OUTPUT}" "${header}")
