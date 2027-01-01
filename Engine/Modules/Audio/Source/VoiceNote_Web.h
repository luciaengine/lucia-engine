#pragma once

#include <emscripten/em_js.h>

// Session IDs cross the web ABI. Closures own their MediaStream until the tab hides,
// recording ends or the editor cancels. No microphone data goes over the network.
// Numeric phases mirror VoiceNote::Phase.
EM_JS(int, GeVoiceNoteStart, (const char* data, size_t length, int rate, int limit), {
    const notes = Module.geVoiceNotes || (Module.geVoiceNotes = new Map());
    const id = Module.geVoiceNext = ((Module.geVoiceNext || 0) + 1) & 0x7fffffff || 1;
    const note = { phase: data ? 4 : 1, chunks: [], timer: 0 };
    notes.set(id, note);
    const current = () => notes.get(id) === note;
    const release = () => {
        clearTimeout(note.timer);
        if (note.stream) {
            for (const track of note.stream.getTracks()) track.stop();
            note.stream = null;
        }
        if (note.player) {
            note.player.pause();
            note.player = null;
        }
        if (note.url) {
            URL.revokeObjectURL(note.url);
            note.url = null;
        }
    };
    const close = (phase, reason = 0) => {
        if (!current()) return;
        note.phase = phase;
        note.reason = reason;
        release();
        note.chunks = [];
        document.removeEventListener('visibilitychange', hide);
        removeEventListener('pagehide', note.cancel);
    };
    note.cancel = () => {
        close(0);
        notes.delete(id);
        if (note.recorder?.state === 'recording') note.recorder.stop();
    };
    note.finish = () => {
        if (note.phase !== 2) return;
        note.phase = 3;
        try {
            note.recorder.stop();
            release();
        } catch { close(6, 3); }
    };
    const hide = () => {
        if (!document.hidden) return;
        if (note.phase === 2) note.finish();
        else if (note.phase === 1 || note.phase === 4) note.cancel();
    };
    document.addEventListener('visibilitychange', hide);
    addEventListener('pagehide', note.cancel);
    if (data) {
        try {
            note.url = URL.createObjectURL(new Blob([HEAPU8.slice(data, data + length)]));
            note.player = new Audio(note.url);
            note.player.onended = () => close(0);
            note.player.onerror = () => close(6, 2);
            note.player.play().catch(() => close(6, 2));
        } catch { close(6, 2); }
        return id;
    }
    const start = async () => {
        if (document.hidden || !navigator.mediaDevices?.getUserMedia ||
            typeof MediaRecorder !== 'function' || typeof OfflineAudioContext !== 'function') {
            close(6, 1);
            return;
        }
        try {
            const stream = await navigator.mediaDevices.getUserMedia({ audio: true });
            if (!current()) {
                for (const track of stream.getTracks()) track.stop();
                return;
            }
            note.stream = stream;
            const recorder = note.recorder = new MediaRecorder(stream);
            recorder.ondataavailable = event => {
                if (current() && (note.phase === 2 || note.phase === 3) && event.data.size)
                    note.chunks.push(event.data);
            };
            recorder.onerror = () => close(6, 3);
            recorder.onstop = async () => {
                if (!current() || (note.phase !== 2 && note.phase !== 3)) return;
                note.phase = 3;
                release();
                try {
                    const bytes = await new Blob(note.chunks, { type: recorder.mimeType }).arrayBuffer();
                    if (!current()) return;
                    const context = new OfflineAudioContext(1, 1, rate);
                    const decoded = await context.decodeAudioData(bytes);
                    if (!current()) return;
                    const count = Math.min(limit, decoded.length);
                    const channels = decoded.numberOfChannels;
                    if (!count || !channels) return close(6, 3);
                    note.samples = new Float32Array(count);
                    for (let c = 0; c < channels; ++c) {
                        const samples = decoded.getChannelData(c);
                        for (let i = 0; i < count; ++i) note.samples[i] += samples[i] / channels;
                    }
                    close(5);
                } catch { close(6, 3); }
            };
            recorder.start();
            note.phase = 2;
            note.start = performance.now();
            note.timer = setTimeout(note.finish, 1000 * limit / rate);
        } catch { close(6, 1); }
    };
    start();
    return id;
});

EM_JS(void, GeVoiceNoteFinish, (int id), {
    Module.geVoiceNotes?.get(id)?.finish();
});

EM_JS(void, GeVoiceNoteCancel, (int id), {
    Module.geVoiceNotes?.get(id)?.cancel();
});

EM_JS(int, GeVoiceNotePhase, (int id), {
    return Module.geVoiceNotes?.get(id)?.phase || 0;
});

EM_JS(int, GeVoiceNoteError, (int id), {
    return Module.geVoiceNotes?.get(id)?.reason || 0;
});

EM_JS(int, GeVoiceNoteSeconds, (int id), {
    const note = Module.geVoiceNotes?.get(id);
    return note?.phase === 2 ? Math.floor((performance.now() - note.start) / 1000) : 0;
});

EM_JS(int, GeVoiceNoteCopy, (int id, float* ptr, int capacity), {
    const samples = Module.geVoiceNotes?.get(id)?.samples;
    if (!samples || capacity <= 0) return 0;
    const src = samples.subarray(0, capacity);
    HEAPF32.set(src, ptr >>> 2);
    return src.length;
});
