file(READ "${SOURCE}" miniaudio)

# A valid short loop can reach its boundary multiple times in one page. Count
# only consecutive empty loop iterations, including successful reads that reach
# the boundary on a later call with zero frames remaining.
set(before [=[        totalFramesProcessed += framesProcessed;

        /*
        If we encountered an error from the read callback]=])
set(after [=[        totalFramesProcessed += framesProcessed;
        if (framesProcessed != 0) {
            emptyLoopCounter = 0;
        }

        /*
        If we encountered an error from the read callback]=])
string(FIND "${miniaudio}" "${before}" found)
if(found EQUAL -1)
    message(FATAL_ERROR "Recheck the Blit short-loop fix for this miniaudio revision")
endif()
string(REPLACE "${before}" "${after}" miniaudio "${miniaudio}")

# Re-prime the page queue after changing loop mode, even at the same cursor.
set(same_frame_shortcut [=[    /* If we're not already seeking and we're sitting on the same frame, just make this a no-op. */
    if (ma_atomic_load_32(&pDataStream->seekCounter) == 0) {
        if (ma_atomic_load_64(&pDataStream->absoluteCursor) == frameIndex) {
            return MA_SUCCESS;
        }
    }

]=])
string(FIND "${miniaudio}" "${same_frame_shortcut}" found)
if(found EQUAL -1)
    message(FATAL_ERROR "Recheck the Blit stream re-prime fix for this miniaudio revision")
endif()
string(REPLACE "${same_frame_shortcut}" "" miniaudio "${miniaudio}")
file(WRITE "${OUTPUT}" "${miniaudio}")
