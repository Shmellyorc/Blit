# Only patch private build copies of the pinned sources. A canceled image
# is discarded by the decoder after the canvas and document unwind.
function(replace_once input anchor replacement output)
    string(FIND "${${input}}" "${anchor}" first)
    string(FIND "${${input}}" "${anchor}" last REVERSE)
    if(first LESS 0 OR NOT first EQUAL last)
        message(FATAL_ERROR "Recheck ${input} patch for this revision at ${anchor}")
    endif()
    string(REPLACE "${anchor}" "${replacement}" patched "${${input}}")
    set(${output} "${patched}" PARENT_SCOPE)
endfunction()

# Break the sibling loop so each enclosing group restores its own state.
file(READ "${SOURCE}" plutosvg)
replace_once(plutosvg "#include <stdint.h>" [=[#include <stdint.h>
extern bool blit_image_decode_canceled(void);]=] plutosvg)
replace_once(plutosvg [=[        while(child) {
            context->depth++;]=] [=[        while(child) {
            if(blit_image_decode_canceled()) break;
            context->depth++;]=] plutosvg)
# A canceled fill must not start expanding a dashed stroke on the same path.
replace_once(plutosvg [=[    if(apply_paint(state, context, &stroke)) {]=]
    [=[    if(apply_paint(state, context, &stroke)) {
        if(blit_image_decode_canceled()) return;]=] svg)

file(READ "${RASTER}" plutovg)
replace_once(plutovg "#include <stddef.h>" [=[#include <stddef.h>
#include <stdbool.h>
extern bool blit_image_decode_canceled(void);]=] plutovg)
# Only skip contours after one band has traversed the entire outline.
# Pool overflow can interrupt a traversal, so enable this on success only.
replace_once(plutovg "    TPos       ycount;" [=[    TPos       ycount;
    bool       blit_skip_contours;]=] plutovg)
replace_once(plutovg "    gray_compute_cbox( RAS_VAR );" [=[    gray_compute_cbox( RAS_VAR );
    ras.blit_skip_contours = false;]=] plutovg)
replace_once(plutovg "          gray_sweep( RAS_VAR);" [=[          ras.blit_skip_contours = ras.outline.n_contours > 1;
          gray_sweep( RAS_VAR);]=] plutovg)

# The outline uses 26.6 coordinates. Compare whole rows as in gray_compute_cbox.
# All points, including curve controls, must lie on the same side of the band.
replace_once(plutovg "      limit = outline->points + last;" [=[      PWorker worker = (PWorker)user;
      if ( ras.blit_skip_contours )
      {
        TPos y = outline->points[first].y >> 6;
        int i = first + 1;
        if ( y < ras.min_ey )
        {
          while ( i <= last && (outline->points[i].y >> 6) < ras.min_ey )
            ++i;
          if ( i > last ) goto Close;
        }
        else if ( y >= ras.max_ey )
        {
          while ( i <= last && (outline->points[i].y >> 6) >= ras.max_ey )
            ++i;
          if ( i > last ) goto Close;
        }
      }
      limit = outline->points + last;]=] plutovg)
# The non-retrying exit frees the band pool and outline normally.
replace_once(plutovg [=[        error = gray_convert_glyph_inner( RAS_VAR );]=]
    [=[        if ( blit_image_decode_canceled() )
          return 1;
        error = gray_convert_glyph_inner( RAS_VAR );]=] raster)
file(WRITE "${OUTPUT}" "${svg}")
file(WRITE "${RASTER_OUTPUT}" "${raster}")
