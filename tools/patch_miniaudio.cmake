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

# A sound may prefetch hundreds of source frames. Report only the input
# actually consumed by pitch conversion, once per mixer pass. The hooks
# live in miniaudio_backend.c and apply only to Blit playback voices.
function(patch_sound before after)
    string(FIND "${miniaudio}" "${before}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "Recheck the Blit mixer hook for this miniaudio revision: ${before}")
    endif()
    string(REPLACE "${before}" "${after}" patched "${miniaudio}")
    set(miniaudio "${patched}" PARENT_SCOPE)
endfunction()
patch_sound("    ma_uint32 processingCacheCap;" [=[    ma_uint32 processingCacheCap;
    ma_atomic_uint64 blitCursor;
    ma_atomic_uint32 blitLooping;
    ma_bool32 blitTailConsumed;
    ma_uint64 blitLoopBegin, blitLoopEnd;]=])
patch_sound("    ma_sound* pSound = (ma_sound*)pNode;" [=[    ma_sound* pSound = (ma_sound*)pNode;
    ma_uint32 consumed = 0;]=])
patch_sound([=[    seekTarget = ma_atomic_load_64(&pSound->seekTarget);
    if (seekTarget != MA_SEEK_TARGET_NONE) {
        ma_data_source_seek_to_pcm_frame(pSound->pDataSource, seekTarget);]=]
    [=[    if (pSound->blitLoopEnd != 0) {
        blit_audio_prepare(pSound);
        seekTarget = MA_SEEK_TARGET_NONE;
    } else {
        seekTarget = ma_atomic_load_64(&pSound->seekTarget);
    }
    if (seekTarget != MA_SEEK_TARGET_NONE) {
        ma_data_source_seek_to_pcm_frame(pSound->pDataSource, seekTarget);]=])
patch_sound("                pSound->processingCacheFramesRemaining -= frameCountIn;"
    [=[                pSound->processingCacheFramesRemaining -= frameCountIn;
                consumed += frameCountIn;]=])
patch_sound("                    ma_sound_set_at_end(pSound, MA_TRUE);" [=[                    if (pSound->blitLoopEnd != 0 && !ma_sound_is_looping(pSound)) {
                        pRunningFramesOut = ma_offset_pcm_frames_ptr_f32(ppFramesOut[0], totalFramesRead, ma_node_get_output_channels(pNode, 0));
                        totalFramesRead += blit_audio_drain(pSound, pRunningFramesOut, framesRemaining, dataSourceChannels);
                    } else {
                        ma_sound_set_at_end(pSound, MA_TRUE);
                    }]=])
patch_sound("    *pFrameCountOut = totalFramesRead;" [=[    *pFrameCountOut = totalFramesRead;
    if (pSound->blitLoopEnd != 0 && consumed != 0) {
        blit_audio_advance(pSound, consumed);
    }]=])

# The engine's rate-ratio helper truncates to thousandths. Use millihertz
# for the 48 kHz float mixer and keep that denominator across pitch changes.
# Reducing to 1/1 on a return to normal pitch would lose fractional time.
patch_sound("    gcf = ma_gcf_u32(pResampler->config.sampleRateIn, pResampler->config.sampleRateOut);"
    [=[    gcf = sampleRateOut == BLIT_MIX_RATE_MILLIHZ && pResampler->config.format == ma_format_f32 &&
          pResampler->config.lpfOrder == 0 ? 1 : ma_gcf_u32(sampleRateIn, sampleRateOut);]=])
patch_sound("((oldRateTimeFract * newSampleRateOut) / oldSampleRateOut);"
    "(ma_uint32)(((ma_uint64)oldRateTimeFract * newSampleRateOut) / oldSampleRateOut);")
patch_sound("        ma_resampler_set_rate_ratio(&pEngineNode->resampler, basePitch * pEngineNode->oldPitch * pEngineNode->oldDopplerPitch);"
    [=[        double rate = blit_audio_rate(pEngineNode->sampleRate, pEngineNode->oldPitch, pEngineNode->oldDopplerPitch);
        if (pEngineNode->resampler.pBackendVTable == &g_ma_linear_resampler_vtable &&
            pEngineNode->resampler.format == ma_format_f32 && pEngineNode->resampler.state.linear.config.lpfOrder == 0 &&
            ma_engine_get_sample_rate(pEngineNode->pEngine) == BLIT_MIX_RATE_MILLIHZ / 1000 &&
            rate >= 1 && rate <= UINT32_MAX) {
            ma_resampler_set_rate(&pEngineNode->resampler, (ma_uint32)rate, BLIT_MIX_RATE_MILLIHZ);
        } else {
            ma_resampler_set_rate_ratio(&pEngineNode->resampler, basePitch * pEngineNode->oldPitch * pEngineNode->oldDopplerPitch);
        }]=])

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

# Clear invalid float input before channel conversion or resampling.
# Check decoded output on the loading path, before voice interpolation.
set(cache_read "result = ma_data_source_read_pcm_frames(pDecoder->pBackend, pDecoder->pInputCache, pDecoder->inputCacheCap, &pDecoder->inputCacheRemaining);")
patch_sound("${cache_read}" "${cache_read}
                        if (internalFormat == ma_format_f32) {
                            blit_audio_sanitize((float*)pDecoder->pInputCache, pDecoder->inputCacheRemaining * internalChannels);
                        }")
set(stack_read "result = ma_data_source_read_pcm_frames(pDecoder->pBackend, pIntermediaryBuffer, framesToReadThisIterationIn, &framesReadThisIterationIn);")
patch_sound("${stack_read}" "${stack_read}
                        if (internalFormat == ma_format_f32) {
                            blit_audio_sanitize((float*)pIntermediaryBuffer, framesReadThisIterationIn * internalChannels);
                        }")
set(advance "pDecoder->readPointerInPCMFrames += totalFramesReadOut;")
patch_sound("${advance}" "if (pFramesOut != NULL && pDecoder->outputFormat == ma_format_f32) {
        blit_audio_sanitize((float*)pFramesOut, totalFramesReadOut * pDecoder->outputChannels);
    }
    ${advance}")

# Only the first attachment can write directly to the graph buffer. Other
# attachments must not replace a finite partial mix with an invalid sum.
set(first_read "                    result = ma_node_read_pcm_frames(pOutputBus->pNode, pOutputBus->outputBusIndex, pRunningFramesOut, framesToRead, &framesJustRead, globalTime + framesProcessed);")
patch_sound("${first_read}" "${first_read}
                    const ma_node_base* source = (const ma_node_base*)pOutputBus->pNode;
                    if ((source->vtable->flags & MA_NODE_FLAG_PASSTHROUGH) == 0) {
                        blit_audio_sanitize(pRunningFramesOut, (ma_uint64)framesJustRead * inputChannels);
                    }")
patch_sound("ma_mix_pcm_frames_f32(pRunningFramesOut, pPreMixBuffer, framesJustRead, inputChannels, /*volume*/1);"
    [=[for (ma_uint64 i = 0; i < (ma_uint64)framesJustRead * inputChannels; ++i) {
                                    float sum = pRunningFramesOut[i] + pPreMixBuffer[i];
                                    pRunningFramesOut[i] = isfinite(sum) ? sum : pRunningFramesOut[i];
                                }]=])

# Passthrough buses already received a finite mix. Only amplification
# can overflow it. Use the same atomic volume read for both decisions.
patch_sound("    ma_apply_volume_factor_f32(pFramesOut, totalFramesRead * ma_node_get_output_channels(pNodeBase, outputBusIndex), ma_node_output_bus_get_volume(&pNodeBase->pOutputBuses[outputBusIndex]));"
    [=[    {
        float volume = ma_node_output_bus_get_volume(&pNodeBase->pOutputBuses[outputBusIndex]);
        ma_uint64 samples = (ma_uint64)totalFramesRead * ma_node_get_output_channels(pNodeBase, outputBusIndex);
        if (volume > 1 && pFramesOut != NULL) {
            for (ma_uint64 i = 0; i < samples; ++i) {
                pFramesOut[i] = blit_audio_finite(pFramesOut[i] * volume);
            }
        } else {
            ma_apply_volume_factor_f32(pFramesOut, samples, volume);
        }
    }]=])

# A bad channel must not persist in the filter or reset its peers.
patch_sound("        pY[c]           = y;
        pBQ->pR1[c].f32 = r1;"
    [=[        if (!isfinite(r1) || !isfinite(r2)) r1 = r2 = 0.0f;
        pY[c]           = blit_audio_finite(y);
        pBQ->pR1[c].f32 = r1;]=])
foreach(filter IN ITEMS pLPF pHPF)
    patch_sound("        pY[c]            = y;
        ${filter}->pR1[c].f32 = y;"
        "        pY[c] = ${filter}->pR1[c].f32 = blit_audio_finite(y);")
endforeach()
file(WRITE "${OUTPUT}" "${miniaudio}")

# Keep the reverb's other taps and delay positions intact.
get_filename_component(root "${SOURCE}" DIRECTORY)
get_filename_component(destination "${OUTPUT}" DIRECTORY)
file(READ "${root}/extras/nodes/ma_reverb_node/verblib.h" miniaudio)
# Blit uses the stereo sum with the default input width. Once the sum
# is finite, each comb receives at most 0.015 * FLT_MAX. Damping blends
# two stored values and feedback is at most 0.7 + 0.28. Thus each comb
# stays below 0.76 * FLT_MAX, even allowing for rounding. Check the sum
# and allpass stages, without rechecking each comb on every frame.
foreach(setting IN ITEMS "fixedgain 0.015f" "scaleroom 0.28f" "offsetroom 0.7f"
        "initialinputwidth 0.0f" "scaledamp 0.8f")
    string(FIND "${miniaudio}" "#define verblib_${setting}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "Recheck the reverb feedback bounds for this revision")
    endif()
endforeach()
foreach(expr IN ITEMS "-input + bufout" "input + ( bufout * allpass->feedback )"
        "( input_buffer[0] + input_buffer[1] ) * verb->gain")
    patch_sound("= ${expr};" "= blit_audio_finite(${expr});")
endforeach()
file(WRITE "${destination}/blit_verblib.h" "${miniaudio}")
