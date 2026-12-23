# Audio engine: processing graph, transport, mixer, DSP and audio I/O.
# Never depends on any UI module (see CLAUDE.md, Architecture).

add_library(daw_engine STATIC
    src/Arrangement.cpp
    src/AutomationCurve.cpp
    src/AudioSource.cpp
    src/BeatGrid.cpp
    src/Audition.cpp
    src/Engine.cpp
    src/Mixer.cpp
    src/NotePlayback.cpp
    src/OfflineRenderer.cpp
    src/Recorder.cpp
    src/Sample.cpp
    src/TimelineHistory.cpp
    src/Transport.cpp
    src/dsp/BandLimitedWaves.cpp
    src/dsp/DelayLine.cpp
    src/dsp/Envelope.cpp
    src/dsp/FaderLaw.cpp
    src/dsp/Fft.cpp
    src/dsp/GainRamp.cpp
    src/dsp/InputMeters.cpp
    src/dsp/LatencyProbe.cpp
    src/dsp/MeterBallistics.cpp
    src/dsp/Metronome.cpp
    src/dsp/PanLaw.cpp
    src/dsp/PeakLevelMeter.cpp
    src/dsp/Resampler.cpp
    src/dsp/SincInterpolator.cpp
    src/dsp/WaveformPeaks.cpp
    src/io/AudioFormats.cpp
    src/io/Mp3Encoder.cpp
    src/io/Stretch.cpp
    src/fx/BuiltInEffects.cpp
    src/fx/Compressor.cpp
    src/fx/Delay.cpp
    src/fx/DrumSampler.cpp
    src/fx/EffectInstance.cpp
    src/fx/Equaliser.cpp
    src/fx/Limiter.cpp
    src/fx/Parameter.cpp
    src/fx/Reverb.cpp
    src/fx/SampleInstrument.cpp
    src/fx/Sampler.cpp
    src/fx/Synth.cpp
    src/io/AudioDeviceHost.cpp
    src/io/AudioFileLoader.cpp
    src/io/Bounce.cpp
    src/io/DiskStreamer.cpp
    src/io/RecordingWriter.cpp
    src/io/SourcePool.cpp
    src/io/WavRepair.cpp
    src/midi/EventBuffer.cpp
    src/midi/HeldNotes.cpp
    src/midi/LiveInput.cpp
    src/plugins/PluginEffect.cpp
    src/plugins/PluginLayout.cpp
    src/plugins/PluginSlot.cpp
    src/plugins/RunningPlugin.cpp
    src/rt/AudioFifo.cpp
    src/rt/ForeignCode.cpp)
add_library(daw::engine ALIAS daw_engine)

# Microphone permission: asked through AVFoundation on Apple systems.
if(APPLE)
    target_sources(daw_engine PRIVATE src/io/MicrophoneAccess_apple.mm)
    target_link_libraries(daw_engine PRIVATE "-framework AVFoundation")
else()
    target_sources(daw_engine PRIVATE src/io/MicrophoneAccess.cpp)
endif()

target_include_directories(daw_engine PUBLIC include PRIVATE src)
target_compile_features(daw_engine PUBLIC cxx_std_20)
target_link_libraries(daw_engine PUBLIC daw::juce)
target_link_libraries(daw_engine PRIVATE daw_signalsmith)
daw_enable_warnings(daw_engine)
