# Only patch private build copies of the pinned sources. A canceled image
# is discarded by the decoder after the canvas and document unwind.
function(replace_once input anchor replacement output)
    string(FIND "${${input}}" "${anchor}" first)
    string(FIND "${${input}}" "${anchor}" last REVERSE)
    if(first LESS 0 OR NOT first EQUAL last)
        message(FATAL_ERROR "Recheck ${input} cancellation for this revision at ${anchor}")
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

# Use the rasterizer's non-retrying exit. Its caller frees the band pool
# and outline normally, including after a retry with a larger pool.
file(READ "${RASTER}" plutovg)
replace_once(plutovg "#include <stddef.h>" [=[#include <stddef.h>
#include <stdbool.h>
extern bool blit_image_decode_canceled(void);]=] plutovg)
replace_once(plutovg [=[        error = gray_convert_glyph_inner( RAS_VAR );]=]
    [=[        if ( blit_image_decode_canceled() )
          return 1;
        error = gray_convert_glyph_inner( RAS_VAR );]=] raster)
file(WRITE "${OUTPUT}" "${svg}")
file(WRITE "${RASTER_OUTPUT}" "${raster}")
