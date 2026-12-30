# Build a private copy. Break the sibling loop so each enclosing group
# restores its own state. The image decoder discards the partial surface.
file(READ "${SOURCE}" source)
set(anchor [=[        while(child) {
            context->depth++;]=])
string(FIND "${source}" "${anchor}" first)
string(FIND "${source}" "${anchor}" last REVERSE)
if(first LESS 0 OR NOT first EQUAL last)
    message(FATAL_ERROR "Recheck SVG traversal for this PlutoSVG revision")
endif()
string(REPLACE "${anchor}" [=[        extern bool blit_image_decode_canceled(void);
        unsigned int blit_poll = 0;
        while(child) {
            if((blit_poll++ & 31) == 0 && blit_image_decode_canceled()) break;
            context->depth++;]=] patched "${source}")
file(WRITE "${OUTPUT}" "${patched}")
