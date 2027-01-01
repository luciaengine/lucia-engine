import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { test } from 'node:test';

const input = new URL('../../Engine/Modules/Platform/Source/Speech/Speech_Web.cpp', import.meta.url);

async function fixture({ supported = true, consent = true, remote = false } = {}) {
    const source = await readFile(input, 'utf8');
    const functions = {};
    const events = new Map();
    const requests = [];
    const words = [];
    const prompts = [];
    let aborts = 0, stops = 0, cancels = 0;
    class Recognition {
        start() { requests.push(this); }
        stop() { ++stops; }
        abort() { ++aborts; }
    }
    const browser = {
        isSecureContext: true,
        webkitSpeechRecognition: supported ? Recognition : undefined,
        SpeechSynthesisUtterance: supported ? class { constructor(text) { this.text = text; } } : undefined,
        speechSynthesis: supported ? {
            speak(utterance) { words.push(utterance); },
            cancel() { ++cancels; },
            getVoices() { return [{ lang: 'en-US', localService: !remote }]; },
        } : undefined,
        confirm(text) { prompts.push(text); return consent; },
        addEventListener: (key, fn) => events.set(key, fn),
        removeEventListener: (key, fn) => { if (fn === events.get(key)) events.delete(key); },
    };
    const scope = {
        Module: {},
        globalThis: browser,
        document: browser,
        navigator: { language: 'en-US' },
        UTF8ToString(value) { return value; },
        stringToUTF8(value, output, size) {
            assert.ok(Buffer.byteLength(value) < size);
            output.text = value;
        },
        lengthBytesUTF8(text) { return Buffer.byteLength(text); },
        setTimeout() { return 1; }, clearTimeout() {},
    };
    for (const [, name, args, body] of source.matchAll(/EM_JS\(\w+, (GeSpeech\w+), \(([^)]*)\), \{([\s\S]*?)\n\}\);/g)) {
        const params = args ? args.split(',').map(arg => arg.trim().split(' ').at(-1)) : [];
        functions[name.slice('GeSpeech'.length)] =
            new Function(...Object.keys(scope), ...params, body).bind(null, ...Object.values(scope));
    }
    return { ...functions, requests, words, events, prompts, browser,
        count: () => ({ aborts, stops, cancels }) };
}

test('absent speech APIs leave typing available without permission requests', async () => {
    const f = await fixture({ supported: false });
    assert.ok(!f.CanListen());
    assert.ok(!f.CanSpeak());
    assert.equal(f.prompts.length, 0);
});

test('refusing browser speech services never opens the mic or sends text to a remote voice', async () => {
    const f = await fixture({ consent: false, remote: true });
    assert.ok(f.CanListen() && f.CanSpeak());
    assert.equal(f.prompts.length, 0);
    assert.ok(f.Listen(100) < 0);
    assert.equal(f.Speak('Read this', 9), 0);
    assert.equal(f.requests.length + f.words.length, 0);
    assert.equal(f.prompts.length, 2);
});

test('finish waits for the last words and a canceled recognizer cannot replace a new draft', async () => {
    const f = await fixture();
    const id = f.Listen(100);
    assert.ok(id > 0);
    const first = f.requests[0];
    first.onstart();
    const result = first.onresult;
    const end = first.onend;
    const draft = {};
    result({ results: [[{ transcript: 'Turn' }]] });
    assert.ok(f.Poll(id, draft, 100) > 0);
    assert.equal(draft.text, 'Turn');
    f.Finish(id);
    assert.equal(f.count().stops, 1);
    result({ results: [[{ transcript: 'Turn' }], [{ transcript: 'to port.' }]] });
    end();
    assert.equal(f.Poll(id, draft, 100), 0);
    assert.equal(draft.text, 'Turn to port.');
    f.Cancel(id);
    const second = f.Listen(100);
    const fresh = {};
    result({ results: [[{ transcript: 'old message' }]] });
    end();
    f.Cancel(id);
    assert.ok(f.Poll(second, fresh, 100) > 0);
    assert.ok(!fresh.text);
    f.Cancel(second);
    assert.equal(f.count().aborts, 1);
    assert.equal(f.events.size, 0);
});

test('tab hiding, permission failure and excess text end without submitting a partial command', async () => {
    for (const cause of ['hidden', 'denied', 'size']) {
        const f = await fixture();
        const id = f.Listen(12);
        const mic = f.requests[0];
        mic.onstart();
        if (cause === 'hidden') {
            f.browser.hidden = true;
            f.events.get('visibilitychange')();
        } else if (cause === 'denied') {
            mic.onerror({ error: 'not-allowed' });
        } else {
            mic.onresult({ results: [[{ transcript: 'αβγδεζ' }]] });
        }
        const draft = {};
        assert.ok(f.Poll(id, draft, 12) < 0);
        assert.ok(!draft.text);
        assert.equal(f.events.size, 0);
        if (cause !== 'denied') assert.equal(f.count().aborts, 1);
        f.Cancel(id);
    }
});

test('a local voice can stop and restart without an old completion ending its replacement', async () => {
    const f = await fixture({ consent: false });
    const first = f.Speak('A', 1);
    assert.ok(first > 0 && f.Speaking(first));
    assert.equal(f.prompts.length, 0);
    const end = f.words[0].onend;
    f.Stop(first);
    const next = f.Speak('B', 1);
    end();
    f.Stop(first);
    assert.ok(f.Speaking(next));
    assert.equal(f.count().cancels, 1);
    f.words[1].onerror();
    assert.ok(!f.Speaking(next));
    assert.equal(f.events.size, 0);
});
