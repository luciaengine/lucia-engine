#!/usr/bin/env node
/**
 * Lucia Engine Static Documentation Site Generator
 *
 * Builds the 100% original Lucia Engine documentation under Tools/DocsSite/content/
 * into a static HTML site styled to match https://luciaengine.com, ready to host
 * at https://luciaengine.com/docs/.
 *
 * Usage:
 *   node Tools/DocsSite/build.mjs [--out build/docs-site/docs] [--base /docs/] [--check]
 */

import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..', '..');
const CONTENT_DIR = path.join(__dirname, 'content');

const AREAS = [
  { id: 'getting-started', label: 'Getting started', summary: 'Create your first project, build from source, and connect MCP tooling.' },
  { id: 'editor', label: 'Editor', summary: 'Dockable panels, shortcuts, AI Assistant, creative workspaces, world tools, and VCS.' },
  { id: 'scripting', label: 'Scripting & ECS', summary: 'Archetype ECS, CoreCLR C# hot reload, native C++ modules, and gameplay APIs.' },
  { id: 'rendering', label: 'Rendering', summary: 'GPU-driven Vulkan/Metal/DX12/WebGPU renderer, materials, GI, weather, water, and post-processing.' },
  { id: 'terrain', label: 'Terrain', summary: 'CBT terrain, planet sculpting, height streaming, surface rules, and GPU grass.' },
  { id: 'input', label: 'Input', summary: 'Context-aware keyboard, mouse, gamepad, pointer lock, and mobile input.' },
  { id: 'physics', label: 'Physics', summary: 'Jolt Physics bodies, constraints, ragdolls, vehicles, queries, and ocean buoyancy.' },
  { id: 'animation', label: 'Animation', summary: 'Skeletal clips, humanoid retargeting, animation graphs, Foot IK, and Motion Matching.' },
  { id: 'assets', label: 'Assets & Level Design', summary: 'GUID AssetDatabase, importers, block compression, SDF modeling, and PolyMesh.' },
  { id: 'ai', label: 'Navigation & AI', summary: 'Navigation surfaces, autonomous agents, State Trees, option sets, and flocking.' },
  { id: 'audio', label: 'Audio', summary: '3D spatial audio, acoustic scenes, physics impact routing, and procedural synthesis.' },
  { id: 'ui', label: 'UI & Localization', summary: 'Flexbox CSS/UXML interfaces, scaling, SVG, text effects, and ICU localization.' },
  { id: 'packages', label: 'Packages', summary: 'Package Manager, Humanoid, Three.js native runtime, TreeGen Studio, Foil UV, and tinyNeDO.' },
  { id: 'publishing', label: 'Publishing', summary: 'Standalone desktop, Steam Deck, WebAssembly, and mobile game exports.' },
  { id: 'contributing', label: 'Contributing', summary: 'Module map, coding standards, testing workflow, and MIT license compliance.' },
];

function parseArgs(argv) {
  let outDir = path.join(REPO_ROOT, 'build', 'docs-site', 'docs');
  let base = '/docs/';
  let checkOnly = false;
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--out' && argv[i + 1]) outDir = path.resolve(argv[++i]);
    else if (argv[i] === '--base' && argv[i + 1]) base = argv[++i];
    else if (argv[i] === '--check') checkOnly = true;
  }
  if (!base.endsWith('/')) base += '/';
  return { outDir, base, checkOnly };
}

function escapeHtml(str) {
  return String(str)
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

function slugify(text) {
  return text
    .toLowerCase()
    .replace(/`([^`]+)`/g, '$1')
    .replace(/<[^>]+>/g, '')
    .replace(/[^\w\s-]/g, '')
    .trim()
    .replace(/\s+/g, '-');
}

function parseFrontMatter(raw, relPath) {
  const m = raw.match(/^---\r?\n([\s\S]*?)\r?\n---\r?\n?([\s\S]*)$/);
  if (!m) throw new Error(`${relPath}: missing YAML front matter`);
  const yaml = m[1];
  const body = m[2];
  const meta = { title: '', description: '', order: 999 };
  for (const line of yaml.split(/\r?\n/)) {
    const t = line.match(/^title:\s*(.+)$/);
    if (t) meta.title = t[1].trim().replace(/^["']|["']$/g, '');
    const d = line.match(/^description:\s*(.+)$/);
    if (d) meta.description = d[1].trim().replace(/^["']|["']$/g, '');
    const o = line.match(/^\s*order:\s*(\d+)/);
    if (o) meta.order = Number(o[1]);
  }
  if (!meta.title) throw new Error(`${relPath}: front matter missing title`);
  if (!meta.description) throw new Error(`${relPath}: front matter missing description`);
  return { meta, body };
}

function renderInline(text, ctx) {
  // Protect inline code first
  const codeSlots = [];
  let s = text.replace(/`([^`]+)`/g, (_, code) => {
    const idx = codeSlots.length;
    codeSlots.push(`<code>${escapeHtml(code)}</code>`);
    return `\u0000CODE${idx}\u0000`;
  });

  // Escape raw HTML in prose
  s = escapeHtml(s);

  // Badges: :badge[Label]{variant=success}
  s = s.replace(/:badge\[([^\]]+)\](?:\{variant=([a-z]+)\})?/g, (_, label, variant) => {
    const cls = variant ? ` badge-${variant}` : '';
    return `<span class="badge${cls}">${label}</span>`;
  });

  // Links: [label](href)
  s = s.replace(/\[([^\]]+)\]\(([^)]+)\)/g, (_, label, rawHref) => {
    const href = resolveLink(rawHref, ctx);
    const external = /^https?:\/\//.test(href);
    const attrs = external ? ' target="_blank" rel="noopener noreferrer"' : '';
    return `<a href="${escapeHtml(href)}"${attrs}>${label}</a>`;
  });

  // Bold & italic
  s = s.replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>');
  s = s.replace(/\*([^*]+)\*/g, '<em>$1</em>');

  // Restore inline code
  s = s.replace(/\u0000CODE(\d+)\u0000/g, (_, idx) => codeSlots[Number(idx)]);
  return s;
}

function resolveLink(rawHref, ctx) {
  if (/^(https?:|mailto:|#)/.test(rawHref)) {
    if (rawHref.startsWith('#')) {
      ctx.links.push({ targetPage: ctx.pageKey, anchor: rawHref.slice(1), raw: rawHref });
    }
    return rawHref;
  }
  const [filePart, anchor] = rawHref.split('#');
  if (filePart.endsWith('.mdx')) {
    const targetAbs = path.resolve(path.dirname(ctx.absPath), filePart);
    const targetRel = path.relative(CONTENT_DIR, targetAbs).split(path.sep).join('/');
    const targetKey = targetRel.replace(/\.mdx$/, '');
    ctx.links.push({ targetPage: targetKey, anchor: anchor || null, raw: rawHref });
    return `${ctx.base}${targetKey}/${anchor ? '#' + anchor : ''}`;
  }
  return rawHref;
}

function renderMarkdown(md, ctx) {
  const lines = md.replace(/\r\n/g, '\n').split('\n');
  let i = 0;

  function parseBlocks(stopMatcher) {
    const out = [];
    while (i < lines.length) {
      const line = lines[i];
      if (stopMatcher && stopMatcher(line)) {
        i++;
        break;
      }
      if (!line.trim()) {
        i++;
        continue;
      }

      // Fenced code block
      const fence = line.match(/^```([a-zA-Z0-9_-]*)(?:\s+title="([^"]*)")?\s*$/);
      if (fence) {
        const lang = fence[1] || 'text';
        const title = fence[2] || '';
        i++;
        const codeLines = [];
        while (i < lines.length && !lines[i].startsWith('```')) {
          codeLines.push(lines[i++]);
        }
        if (i < lines.length) i++;
        const codeText = codeLines.join('\n');
        out.push(
          `<div class="code-block">` +
            `<div class="code-header">` +
              `<span class="code-title">${escapeHtml(title || lang)}</span>` +
              `<span><span class="code-lang">${escapeHtml(lang)}</span><button class="copy-btn" type="button">Copy</button></span>` +
            `</div>` +
            `<pre><code class="language-${escapeHtml(lang)}">${escapeHtml(codeText)}</code></pre>` +
          `</div>`
        );
        continue;
      }

      // Tabs container: :::::tabs
      if (/^:{5,}tabs\s*$/.test(line)) {
        i++;
        const tabs = [];
        while (i < lines.length && !/^:{5,}\s*$/.test(lines[i])) {
          const tabOpen = lines[i].match(/^:{4}tab\[([^\]]+)\]\s*$/);
          if (tabOpen) {
            const label = tabOpen[1];
            i++;
            const inner = parseBlocks((l) => /^:{4}\s*$/.test(l));
            tabs.push({ label, html: inner });
          } else {
            i++;
          }
        }
        if (i < lines.length) i++;
        const buttons = tabs
          .map((t, idx) => `<button type="button" class="tab-btn${idx === 0 ? ' active' : ''}" data-tab-label="${escapeHtml(t.label)}">${escapeHtml(t.label)}</button>`)
          .join('');
        const panels = tabs
          .map((t, idx) => `<div class="tab-panel${idx === 0 ? ' active' : ''}">${t.html}</div>`)
          .join('');
        out.push(`<div class="tabs"><div class="tab-list">${buttons}</div>${panels}</div>`);
        continue;
      }

      // Steps container: :::steps
      if (/^:{3}steps\s*$/.test(line)) {
        i++;
        const inner = parseBlocks((l) => /^:{3}\s*$/.test(l));
        out.push(`<div class="steps">${inner}</div>`);
        continue;
      }

      // Aside container: :::note / :::tip / :::caution / :::danger
      const asideMatch = line.match(/^:{3}(note|tip|caution|danger)(?:\[([^\]]*)\])?\s*$/);
      if (asideMatch) {
        const kind = asideMatch[1];
        const title = asideMatch[2] || kind.charAt(0).toUpperCase() + kind.slice(1);
        i++;
        const inner = parseBlocks((l) => /^:{3}\s*$/.test(l));
        out.push(`<aside class="aside aside-${kind}"><div class="aside-title">${escapeHtml(title)}</div>${inner}</aside>`);
        continue;
      }

      // Headings
      const h = line.match(/^(#{2,4})\s+(.+)$/);
      if (h) {
        const level = h[1].length;
        const rawText = h[2].trim();
        const id = slugify(rawText);
        ctx.headings.push({ level, text: rawText.replace(/`([^`]+)`/g, '$1'), id });
        out.push(
          `<h${level} id="${escapeHtml(id)}">${renderInline(rawText, ctx)}` +
          `<a class="heading-anchor" href="#${escapeHtml(id)}" aria-label="Link to section">#</a></h${level}>`
        );
        i++;
        continue;
      }

      // Markdown table
      if (line.trim().startsWith('|') && i + 1 < lines.length && /^\s*\|[\s:-|]+\|\s*$/.test(lines[i + 1])) {
        const parseRow = (r) => r.trim().replace(/^\|/, '').replace(/\|$/, '').split('|').map((c) => c.trim());
        const headers = parseRow(line);
        i += 2;
        const rows = [];
        while (i < lines.length && lines[i].trim().startsWith('|')) {
          rows.push(parseRow(lines[i++]));
        }
        const thead = `<thead><tr>${headers.map((c) => `<th>${renderInline(c, ctx)}</th>`).join('')}</tr></thead>`;
        const tbody = `<tbody>${rows.map((r) => `<tr>${r.map((c) => `<td>${renderInline(c, ctx)}</td>`).join('')}</tr>`).join('')}</tbody>`;
        out.push(`<div class="table-wrap"><table>${thead}${tbody}</table></div>`);
        continue;
      }

      // Unordered list
      if (/^\s*[-*]\s+/.test(line)) {
        const items = [];
        while (i < lines.length && /^\s*[-*]\s+/.test(lines[i])) {
          items.push(lines[i].replace(/^\s*[-*]\s+/, ''));
          i++;
        }
        out.push(`<ul>${items.map((it) => `<li>${renderInline(it, ctx)}</li>`).join('')}</ul>`);
        continue;
      }

      // Ordered list
      if (/^\s*\d+\.\s+/.test(line)) {
        const items = [];
        while (i < lines.length && /^\s*\d+\.\s+/.test(lines[i])) {
          items.push(lines[i].replace(/^\s*\d+\.\s+/, ''));
          i++;
        }
        out.push(`<ol>${items.map((it) => `<li>${renderInline(it, ctx)}</li>`).join('')}</ol>`);
        continue;
      }

      // Paragraph
      const para = [];
      while (
        i < lines.length &&
        lines[i].trim() &&
        !/^(#{2,4}\s|```|:{3,}|\s*[-*]\s+|\s*\d+\.\s+|\|)/.test(lines[i])
      ) {
        para.push(lines[i++].trim());
      }
      if (para.length) {
        out.push(`<p>${renderInline(para.join(' '), ctx)}</p>`);
      } else if (i < lines.length) {
        // Fallback: consume any unmatched line to guarantee forward progress
        out.push(`<p>${renderInline(lines[i++].trim(), ctx)}</p>`);
      }
    }
    return out.join('\n');
  }

  return parseBlocks(null);
}

const FLAME_MARK_WEBP = path.join(__dirname, 'flame-mark.webp');

function fileHash(filePath) {
  return crypto.createHash('sha1').update(fs.readFileSync(filePath)).digest('hex').slice(0, 10);
}

function renderLayout({ title, description, base, sidebarHtml, mainHtml, tocHtml, isHome, assetVer }) {
  const fullTitle = isHome ? 'Lucia Engine Documentation' : `${title} — Lucia Engine Docs`;
  return `<!doctype html>
<html lang="en" data-base="${escapeHtml(base)}">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>${escapeHtml(fullTitle)}</title>
  <meta name="description" content="${escapeHtml(description)}">
  <meta name="docs-version" content="${escapeHtml(assetVer.site)}">
  <link rel="preconnect" href="https://fonts.googleapis.com">
  <link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>
  <link href="https://fonts.googleapis.com/css2?family=Cormorant+Garamond:wght@500&family=DM+Sans:ital,wght@0,400;0,500;0,600;0,700;1,400&family=JetBrains+Mono:wght@400;500&display=swap" rel="stylesheet">
  <link rel="icon" type="image/webp" href="${escapeHtml(base)}assets/flame-mark.webp?v=${assetVer.flame}">
  <link rel="stylesheet" href="${escapeHtml(base)}assets/styles.css?v=${assetVer.css}">
</head>
<body>
  <header class="site-header">
    <div class="header-inner">
      <div class="header-left">
        <button id="menu-toggle" class="menu-toggle" type="button" aria-label="Toggle navigation">☰</button>
        <a class="brand" href="${escapeHtml(base)}">
          <img class="brand-mark" src="${escapeHtml(base)}assets/flame-mark.webp?v=${assetVer.flame}" alt="">
          <span class="brand-wordmark">LUCIA</span>
        </a>
      </div>
      <nav class="header-nav" aria-label="Primary">
        <a href="https://luciaengine.com">luciaengine.com</a>
        <a href="https://github.com/luciaengine/lucia-engine" target="_blank" rel="noopener noreferrer">GitHub</a>
        <a href="https://discord.gg/WG9GAa8JgD" target="_blank" rel="noopener noreferrer">Discord</a>
      </nav>
    </div>
  </header>

  <div class="docs-shell${isHome ? ' is-home' : ''}">
    <aside id="sidebar" class="sidebar" aria-label="Documentation sections">
      <div class="sidebar-search-wrap">
        <div class="sidebar-search-box">
          <svg class="search-icon" viewBox="0 0 20 20" fill="none" aria-hidden="true">
            <circle cx="9" cy="9" r="5.5" stroke="currentColor" stroke-width="1.6"/>
            <path d="M13.5 13.5L17 17" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"/>
          </svg>
          <input id="search-input" class="sidebar-search-input" type="search" placeholder="Search docs…" autocomplete="off" aria-label="Search documentation">
        </div>
      </div>
      <div class="sidebar-scroll">
        <div id="search-results" class="sidebar-search-results" hidden></div>
        <div id="sidebar-nav">
          ${sidebarHtml}
        </div>
      </div>
    </aside>
    <main class="docs-main">
      ${mainHtml}
      <footer class="site-footer">
        <span>Lucia Engine · Made of small sparks &amp; big imagination.</span>
        <span>
          <a href="https://luciaengine.com">Home</a> ·
          <a href="https://github.com/luciaengine/lucia-engine" target="_blank" rel="noopener noreferrer">GitHub (MIT)</a> ·
          <a href="https://discord.gg/WG9GAa8JgD" target="_blank" rel="noopener noreferrer">Discord</a>
        </span>
      </footer>
    </main>
    ${isHome ? '' : `<aside class="toc" aria-label="On this page">${tocHtml}</aside>`}
  </div>

  <script src="${escapeHtml(base)}assets/app.js?v=${assetVer.js}" defer></script>
</body>
</html>
`;
}

function buildSidebar(areasWithPages, activeKey, base) {
  const overviewActive = activeKey === '__home__' ? ' active' : '';
  let html = `<a class="sidebar-overview${overviewActive}" href="${escapeHtml(base)}">Overview</a>`;
  for (const area of areasWithPages) {
    if (area.pages.length === 0) continue;
    const isCurrentArea = area.pages.some((p) => p.key === activeKey);
    const openAttr = isCurrentArea ? ' open' : '';
    html += `<details class="sidebar-group"${openAttr}><summary>${escapeHtml(area.label)}</summary><ul class="sidebar-list">`;
    for (const p of area.pages) {
      const cls = p.key === activeKey ? ' class="active"' : '';
      html += `<li><a href="${escapeHtml(base + p.key + '/')}"${cls}>${escapeHtml(p.meta.title)}</a></li>`;
    }
    html += `</ul></details>`;
  }
  return html;
}

function main() {
  const { outDir, base, checkOnly } = parseArgs(process.argv.slice(2));
  const areasWithPages = [];
  const allPages = [];

  for (const area of AREAS) {
    const dir = path.join(CONTENT_DIR, area.id);
    const pages = [];
    if (fs.existsSync(dir)) {
      for (const name of fs.readdirSync(dir).filter((f) => f.endsWith('.mdx')).sort()) {
        const absPath = path.join(dir, name);
        const raw = fs.readFileSync(absPath, 'utf8');
        const key = `${area.id}/${name.replace(/\.mdx$/, '')}`;
        const { meta, body } = parseFrontMatter(raw, key);
        const ctx = { absPath, pageKey: key, base, headings: [], links: [] };
        const html = renderMarkdown(body, ctx);
        const plainText = body
          .replace(/```[\s\S]*?```/g, ' ')
          .replace(/[#*`>|[\]()]/g, ' ')
          .replace(/\s+/g, ' ')
          .trim()
          .slice(0, 1200);
        const page = { key, area, meta, html, headings: ctx.headings, links: ctx.links, plainText };
        pages.push(page);
      }
      pages.sort((a, b) => a.meta.order - b.meta.order || a.meta.title.localeCompare(b.meta.title));
    }
    areasWithPages.push({ ...area, pages });
    allPages.push(...pages);
  }

  // Validate all internal links & anchors
  const pageMap = new Map(allPages.map((p) => [p.key, p]));
  const errors = [];
  for (const p of allPages) {
    for (const link of p.links) {
      const target = pageMap.get(link.targetPage);
      if (!target) {
        errors.push(`${p.key}.mdx: broken link "${link.raw}" (page "${link.targetPage}" not found)`);
        continue;
      }
      if (link.anchor && !target.headings.some((h) => h.id === link.anchor)) {
        errors.push(`${p.key}.mdx: broken anchor "${link.raw}" (#${link.anchor} not found in ${link.targetPage})`);
      }
    }
  }
  if (errors.length > 0) {
    console.error(`Docs validation failed with ${errors.length} error(s):`);
    for (const err of errors) console.error('  -', err);
    process.exit(1);
  }

  console.log(`Validated ${allPages.length} original Lucia Engine documentation pages across ${areasWithPages.filter((a) => a.pages.length).length} areas (0 broken links).`);
  if (checkOnly) return;

  fs.rmSync(outDir, { recursive: true, force: true });
  fs.mkdirSync(path.join(outDir, 'assets'), { recursive: true });
  fs.copyFileSync(path.join(__dirname, 'styles.css'), path.join(outDir, 'assets', 'styles.css'));
  fs.copyFileSync(path.join(__dirname, 'app.js'), path.join(outDir, 'assets', 'app.js'));
  if (fs.existsSync(FLAME_MARK_WEBP)) {
    fs.copyFileSync(FLAME_MARK_WEBP, path.join(outDir, 'assets', 'flame-mark.webp'));
  }
  const searchIndex = allPages.map((p) => ({
    title: p.meta.title,
    area: p.area.label,
    description: p.meta.description,
    url: `${base}${p.key}/`,
    text: p.plainText,
  }));
  const searchIndexJson = JSON.stringify(searchIndex);
  const assetVer = {
    css: fileHash(path.join(__dirname, 'styles.css')),
    js: fileHash(path.join(__dirname, 'app.js')),
    flame: fs.existsSync(FLAME_MARK_WEBP) ? fileHash(FLAME_MARK_WEBP) : '1',
    site: '',
  };
  assetVer.site = crypto
    .createHash('sha1')
    .update(assetVer.css + assetVer.js + assetVer.flame + searchIndexJson)
    .digest('hex')
    .slice(0, 16);
  fs.writeFileSync(path.join(outDir, 'search-index.json'), searchIndexJson);
  fs.writeFileSync(path.join(outDir, 'docs-version.json'), JSON.stringify({ version: assetVer.site }) + '\n');

  // Home / Overview page
  const cardsHtml = areasWithPages
    .filter((a) => a.pages.length > 0)
    .map((a) => {
      const firstUrl = `${base}${a.pages[0].key}/`;
      return `<a class="doc-card" href="${escapeHtml(firstUrl)}">
        <div class="doc-card-head">
          <h3>${escapeHtml(a.label)}</h3>
          <span class="doc-card-count">${a.pages.length} ${a.pages.length === 1 ? 'page' : 'pages'}</span>
        </div>
        <p>${escapeHtml(a.summary)}</p>
      </a>`;
    })
    .join('\n');

  const homeMain = `
    <section class="hero">
      <h1>Lucia Documentation</h1>
      <p>Official documentation for Lucia Engine — an open-source C++20 game engine with a GPU-driven Vulkan/Metal/WebGPU renderer, archetype ECS, hot-reloadable C# (.NET 10) scripting, and integrated creative workspaces.</p>
      <div class="hero-actions">
        <a class="portal-button" href="${escapeHtml(base)}getting-started/first-project/">Get started →</a>
        <a class="portal-button secondary" href="${escapeHtml(base)}getting-started/building-from-source/">Build from source</a>
      </div>
    </section>
    <div class="section-grid">${cardsHtml}</div>
  `;

  fs.writeFileSync(
    path.join(outDir, 'index.html'),
    renderLayout({
      title: 'Lucia Engine Documentation',
      description: 'Official documentation for Lucia Engine — C++20 GPU-driven rendering, archetype ECS, C# hot-reload scripting, terrain, physics, AI, and creative workspaces.',
      base,
      sidebarHtml: buildSidebar(areasWithPages, '__home__', base),
      mainHtml: homeMain,
      tocHtml: '',
      isHome: true,
      assetVer,
    })
  );

  // Individual doc pages
  for (let idx = 0; idx < allPages.length; idx++) {
    const p = allPages[idx];
    const prev = idx > 0 ? allPages[idx - 1] : null;
    const next = idx < allPages.length - 1 ? allPages[idx + 1] : null;

    const pageNav = `<nav class="page-nav" aria-label="Pagination">
      ${prev ? `<a class="page-nav-link prev" href="${escapeHtml(base + prev.key + '/')}"><span class="page-nav-label">← Previous</span><span class="page-nav-title">${escapeHtml(prev.meta.title)}</span></a>` : '<span></span>'}
      ${next ? `<a class="page-nav-link next" href="${escapeHtml(base + next.key + '/')}"><span class="page-nav-label">Next →</span><span class="page-nav-title">${escapeHtml(next.meta.title)}</span></a>` : '<span></span>'}
    </nav>`;

    const editUrl = `https://github.com/luciaengine/lucia-engine/edit/main/Tools/DocsSite/content/${p.key}.mdx`;
    const mainHtml = `
      <div class="breadcrumbs">
        <a href="${escapeHtml(base)}">Docs</a>
        <span class="sep">/</span>
        <span>${escapeHtml(p.area.label)}</span>
      </div>
      <div class="article-header">
        <h1>${escapeHtml(p.meta.title)}</h1>
        <p class="article-desc">${escapeHtml(p.meta.description)}</p>
      </div>
      <article class="prose">
        ${p.html}
      </article>
      <p style="margin-top:32px;font-size:13px;color:var(--dim);">
        <a href="${escapeHtml(editUrl)}" target="_blank" rel="noopener noreferrer">Edit this page on GitHub →</a>
      </p>
      ${pageNav}
    `;

    const tocItems = p.headings
      .filter((h) => h.level === 2 || h.level === 3)
      .map((h) => `<li class="toc-h${h.level}"><a href="#${escapeHtml(h.id)}">${escapeHtml(h.text)}</a></li>`)
      .join('');
    const tocHtml = tocItems ? `<div class="toc-title">On this page</div><ul class="toc-list">${tocItems}</ul>` : '';

    const pageDir = path.join(outDir, p.key);
    fs.mkdirSync(pageDir, { recursive: true });
    fs.writeFileSync(
      path.join(pageDir, 'index.html'),
      renderLayout({
        title: p.meta.title,
        description: p.meta.description,
        base,
        sidebarHtml: buildSidebar(areasWithPages, p.key, base),
        mainHtml,
        tocHtml,
        isHome: false,
        assetVer,
      })
    );
  }

  console.log(`Built static Lucia docs site -> ${outDir} (base: ${base})`);
}

main();
