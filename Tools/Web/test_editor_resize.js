// Run on a staged Web Editor with browser_gate.py --page index.html
// --viewport 1660 1000 --step "$(cat Tools/Web/test_editor_resize.js)".
// The gate checks the entire console, including the first frame after each shrink.
(async () => {
    const canvas = document.getElementById('canvas');
    const width = canvas.clientWidth;
    const height = canvas.clientHeight;
    const style = document.head.appendChild(document.createElement('style'));

    async function resize(w, h) {
        style.textContent = `#canvas { width: ${w}px; height: ${h}px; }`;
        window.dispatchEvent(new Event('resize'));
        await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
        if (canvas.width !== w || canvas.height !== h)
            throw new Error(`Expected a ${w} x ${h} drawing buffer, got ${canvas.width} x ${canvas.height}`);
    }

    try {
        await resize(width - 1, height);
        await resize(width - 1, height - 1);
        await resize(width, height);
        await resize(970, 680);
    } finally {
        style.remove();
        window.dispatchEvent(new Event('resize'));
    }
})()
