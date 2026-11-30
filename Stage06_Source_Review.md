# Stage 06 pre-implementation source review

Baseline: 9b1c1bf25f592a0fdaddffb084f58861d31b4b57 (stage 05 passing). The previous stage 06 tree is not reused. New source is limited to packet adapter, selection epoch, and connection glue. No replacement inference, echo DSP or custom circular-buffer algorithm.

- Steinberg processing FAQ: https://steinbergmedia.github.io/vst3_dev_portal/pages/FAQ/Processing.html — do not allocate, access network/files, or wait in the audio callback.
- iPlug2 IPlugQueue documentation: https://iplug2.github.io/docs/class_i_plug_queue.html ; pinned source https://github.com/iPlug2/iPlug2/blob/5c2df9dce3f5258acfeff3846a6a9563f382212c/IPlug/IPlugQueue.h — use the existing SPSC implementation without modification. Preallocate fixed-size trivially copyable packets. One producer and one consumer own each queue.
- Boost reference https://www.boost.org/latest/doc/html/doxygen/classboost_1_1lockfree_1_1spsc__queue.html and PortAudio https://github.com/PortAudio/portaudio/blob/master/src/common/pa_ringbuffer.h — reset/flush cannot safely overlap producer/consumer; no shared reset.
- FFmpeg ffplay https://fuchsia.googlesource.com/third_party/ffmpeg/+/upstream/master/fftools/ffplay.c — audio frame serial compared with current packet queue serial. Apply principle only, not FFmpeg code. Reject obsolete input/output packets and in-flight responses by epoch.
- C++ atomics https://en.cppreference.com/w/cpp/atomic/memory_order — publish selection as a single lock-free atomic on x64. Same voice selection leaves epoch unchanged; restart/discontinuity increments epoch.
- Microsoft https://learn.microsoft.com/en-us/windows/win32/sync/using-event-objects — retain original interprocess request/response event synchronization.

Application decisions: fixed packet size 128 frames (transport only, not RVC inference block); same total nominal queue sample capacity as official; bounded 64 obsolete packet removals per audio callback; these limits are not measured optimal values. On failed or pending conversion, output silence rather than unrequested original audio. Existing host latency reporting and 130 ms block settings remain to be addressed in stage 07. The VST3 routing glue, not the upstream inference, is changed. No real models or GPU runtime verified by these tests.
