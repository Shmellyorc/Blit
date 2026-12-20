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

# Browsers can deliver several queued ScriptProcessor callbacks for the same
# playback interval after the game yields the main thread. Mix that interval
# once so the audio clock and voice cursors follow the output device.
set(browser_callback [=[            device.scriptNode.onaudioprocess = function(e) {
                if (device.intermediaryBufferView]=])
set(browser_callback_with_clock [=[            device.scriptNode.onaudioprocess = function(e) {
                if (deviceType == window.miniaudio.device_type.playback && e.playbackTime > 0) {
                    var quantum = 128 / device.webaudio.sampleRate;
                    if (e.playbackTime + quantum < device.nextPlaybackTime) {
                        return;
                    }
                    device.nextPlaybackTime = e.playbackTime + e.outputBuffer.duration;
                }
                if (device.intermediaryBufferView]=])
string(FIND "${miniaudio}" "${browser_callback}" found)
if(found EQUAL -1)
    message(FATAL_ERROR "Recheck the Blit browser playback clock fix for this miniaudio revision")
endif()
string(REPLACE "${browser_callback}" "${browser_callback_with_clock}" miniaudio "${miniaudio}")

file(WRITE "${OUTPUT}" "${miniaudio}")
