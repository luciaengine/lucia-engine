(() => {
  // Mobile sidebar drawer
  const menuBtn = document.getElementById('menu-toggle');
  const sidebar = document.getElementById('sidebar');
  if (menuBtn && sidebar) {
    menuBtn.addEventListener('click', () => sidebar.classList.toggle('open'));
    document.addEventListener('click', (e) => {
      if (sidebar.classList.contains('open') && !sidebar.contains(e.target) && !menuBtn.contains(e.target)) {
        sidebar.classList.remove('open');
      }
    });
  }

  // Copy code buttons
  document.querySelectorAll('.copy-btn').forEach((btn) => {
    btn.addEventListener('click', async () => {
      const code = btn.closest('.code-block')?.querySelector('pre code')?.textContent || '';
      try {
        await navigator.clipboard.writeText(code);
        btn.textContent = 'Copied';
        btn.classList.add('copied');
        setTimeout(() => {
          btn.textContent = 'Copy';
          btn.classList.remove('copied');
        }, 1600);
      } catch {}
    });
  });

  // Synced language tabs (persisted across pages)
  const TAB_STORAGE_KEY = 'lucia-docs-tab-lang';
  function activateLanguage(label) {
    document.querySelectorAll('.tabs').forEach((group) => {
      const buttons = [...group.querySelectorAll('.tab-btn')];
      const panels = [...group.querySelectorAll('.tab-panel')];
      const idx = buttons.findIndex((b) => b.dataset.tabLabel === label);
      if (idx === -1) return;
      buttons.forEach((b, i) => b.classList.toggle('active', i === idx));
      panels.forEach((p, i) => p.classList.toggle('active', i === idx));
    });
  }

  const savedLang = localStorage.getItem(TAB_STORAGE_KEY);
  if (savedLang) activateLanguage(savedLang);

  document.querySelectorAll('.tab-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      const label = btn.dataset.tabLabel;
      localStorage.setItem(TAB_STORAGE_KEY, label);
      activateLanguage(label);
    });
  });

  // Scroll-spy for right-hand TOC
  const tocLinks = [...document.querySelectorAll('.toc-list a')];
  if (tocLinks.length > 0 && 'IntersectionObserver' in window) {
    const headings = tocLinks
      .map((a) => document.getElementById(a.getAttribute('href')?.slice(1) || ''))
      .filter(Boolean);
    const observer = new IntersectionObserver(
      (entries) => {
        for (const entry of entries) {
          if (entry.isIntersecting) {
            tocLinks.forEach((a) =>
              a.classList.toggle('active', a.getAttribute('href') === '#' + entry.target.id)
            );
          }
        }
      },
      { rootMargin: '-80px 0px -70% 0px' }
    );
    headings.forEach((h) => observer.observe(h));
  }

  // Inline sidebar full-text search
  const input = document.getElementById('search-input');
  const resultsEl = document.getElementById('search-results');
  const navEl = document.getElementById('sidebar-nav');
  let indexData = null;
  let selectedIdx = 0;

  async function ensureIndex() {
    if (indexData) return indexData;
    const base = document.documentElement.dataset.base || '/docs/';
    const res = await fetch(base + 'search-index.json');
    indexData = await res.json();
    return indexData;
  }

  function escapeHtml(s) {
    return s.replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  }

  function renderResults(query) {
    if (!resultsEl || !navEl) return;
    const q = query.trim().toLowerCase();
    if (!q) {
      resultsEl.hidden = true;
      resultsEl.innerHTML = '';
      navEl.hidden = false;
      return;
    }
    if (!indexData) return;
    const terms = q.split(/\s+/).filter(Boolean);
    const matches = indexData
      .map((item) => {
        const hay = (item.title + ' ' + item.area + ' ' + item.description + ' ' + item.text).toLowerCase();
        let score = 0;
        for (const t of terms) {
          if (!hay.includes(t)) return null;
          if (item.title.toLowerCase().includes(t)) score += 10;
          if (item.area.toLowerCase().includes(t)) score += 4;
          if (item.description.toLowerCase().includes(t)) score += 3;
          score += 1;
        }
        return { item, score };
      })
      .filter(Boolean)
      .sort((a, b) => b.score - a.score)
      .slice(0, 15)
      .map((x) => x.item);

    selectedIdx = 0;
    navEl.hidden = true;
    resultsEl.hidden = false;
    if (matches.length === 0) {
      resultsEl.innerHTML = '<div class="search-empty">No matching pages.</div>';
      return;
    }
    resultsEl.innerHTML = matches
      .map(
        (m, i) => `
      <a class="search-item${i === 0 ? ' selected' : ''}" href="${escapeHtml(m.url)}">
        <div class="search-item-meta">${escapeHtml(m.area)}</div>
        <div class="search-item-title">${escapeHtml(m.title)}</div>
        <div class="search-item-desc">${escapeHtml(m.description)}</div>
      </a>`
      )
      .join('');
  }

  input?.addEventListener('focus', () => { ensureIndex(); });
  input?.addEventListener('input', async () => {
    await ensureIndex();
    renderResults(input.value);
  });
  input?.addEventListener('keydown', (e) => {
    const items = [...(resultsEl?.querySelectorAll('.search-item') || [])];
    if (e.key === 'Escape') {
      input.value = '';
      renderResults('');
      input.blur();
    } else if (e.key === 'ArrowDown' && items.length) {
      e.preventDefault();
      selectedIdx = (selectedIdx + 1) % items.length;
      items.forEach((el, i) => el.classList.toggle('selected', i === selectedIdx));
      items[selectedIdx].scrollIntoView({ block: 'nearest' });
    } else if (e.key === 'ArrowUp' && items.length) {
      e.preventDefault();
      selectedIdx = (selectedIdx - 1 + items.length) % items.length;
      items.forEach((el, i) => el.classList.toggle('selected', i === selectedIdx));
      items[selectedIdx].scrollIntoView({ block: 'nearest' });
    } else if (e.key === 'Enter' && items[selectedIdx]) {
      e.preventDefault();
      window.location.href = items[selectedIdx].getAttribute('href');
    }
  });

  document.addEventListener('keydown', (e) => {
    if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'k') {
      e.preventDefault();
      sidebar?.classList.add('open');
      input?.focus();
      input?.select();
    }
  });

  // Auto-refresh open tabs when a newer docs build is published (no hard refresh needed)
  const currentDocsVer = document.querySelector('meta[name="docs-version"]')?.content;
  if (currentDocsVer) {
    const base = document.documentElement.dataset.base || '/docs/';
    let checking = false;
    async function checkDocsUpdate() {
      if (document.hidden || checking) return;
      checking = true;
      try {
        const res = await fetch(base + 'docs-version.json', { cache: 'no-store' });
        if (!res.ok) return;
        const data = await res.json();
        if (data?.version && data.version !== currentDocsVer) {
          if (sessionStorage.getItem('lucia-docs-update') !== data.version) {
            sessionStorage.setItem('lucia-docs-update', data.version);
            location.reload();
          }
        }
      } catch {} finally {
        checking = false;
      }
    }
    setTimeout(checkDocsUpdate, 1500);
    setInterval(checkDocsUpdate, 30000);
    window.addEventListener('focus', checkDocsUpdate);
    document.addEventListener('visibilitychange', checkDocsUpdate);
  }
})();
