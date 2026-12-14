// AIVERSE devlog page: devlog.json (built by tools/site/build.py) indexes every entry; the full entries
// load by day (devlog/<YYYY-MM-DD>.json) as the list shows them, PAGE at a time ("Show more" or scrolling
// near the end). When main has newer entries, site/live.js gives its index and the changed days. No framework.
(function () {
  'use strict';
  var I18N = {
    ru: { status: { 'done': 'Готово', 'in-progress': 'В работе', 'experimental': 'Эксперимент' },
          months: ['январь', 'февраль', 'март', 'апрель', 'май', 'июнь', 'июль', 'август', 'сентябрь', 'октябрь', 'ноябрь', 'декабрь'],
          open: 'Открыть снимок: ', verified: 'Проверено', limits: 'Ограничения', more: 'Подробнее', all: 'Все системы',
          none: 'Записей с такими условиями нет.', failed: 'Не удалось загрузить devlog.json.', updated: 'MIT License, обновлено ', loadMore: 'Показать ещё' },
    en: { status: { 'done': 'Done', 'in-progress': 'In progress', 'experimental': 'Experimental' },
          months: ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'],
          open: 'Open frame: ', verified: 'Verified', limits: 'Limitations', more: 'Details', all: 'All systems',
          none: 'No entries match these filters.', failed: 'Could not load devlog.json.', updated: 'MIT License, updated ', loadMore: 'Show more' },
    'de': {"status": {"done": "Fertig", "in-progress": "In Arbeit", "experimental": "Experimentell"}, "months": ["Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober", "November", "Dezember"], "open": "Frame öffnen: ", "verified": "Geprüft", "limits": "Einschränkungen", "more": "Details", "all": "Alle Systeme", "none": "Keine Einträge mit diesen Filtern.", "failed": "devlog.json konnte nicht geladen werden.", "updated": "MIT-Lizenz, aktualisiert ", "loadMore": "Mehr anzeigen"},
    'fr': {"status": {"done": "Terminé", "in-progress": "En cours", "experimental": "Expérimental"}, "months": ["janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre"], "open": "Ouvrir l'image : ", "verified": "Vérifié", "limits": "Limites", "more": "Détails", "all": "Tous les systèmes", "none": "Aucune entrée ne correspond à ces filtres.", "failed": "Impossible de charger devlog.json.", "updated": "Licence MIT, mis à jour le ", "loadMore": "Afficher plus"},
    'es': {"status": {"done": "Hecho", "in-progress": "En curso", "experimental": "Experimental"}, "months": ["enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre", "octubre", "noviembre", "diciembre"], "open": "Abrir fotograma: ", "verified": "Verificado", "limits": "Limitaciones", "more": "Detalles", "all": "Todos los sistemas", "none": "Ninguna entrada coincide con estos filtros.", "failed": "No se pudo cargar devlog.json.", "updated": "Licencia MIT, actualizado el ", "loadMore": "Mostrar más"},
    'pt-BR': {"status": {"done": "Pronto", "in-progress": "Em andamento", "experimental": "Experimental"}, "months": ["janeiro", "fevereiro", "março", "abril", "maio", "junho", "julho", "agosto", "setembro", "outubro", "novembro", "dezembro"], "open": "Abrir quadro: ", "verified": "Verificado", "limits": "Limitações", "more": "Detalhes", "all": "Todos os sistemas", "none": "Nenhuma entrada corresponde a esses filtros.", "failed": "Não foi possível carregar devlog.json.", "updated": "Licença MIT, atualizado em ", "loadMore": "Mostrar mais"},
    'ja': {"status": {"done": "完了", "in-progress": "進行中", "experimental": "実験的"}, "months": ["1月", "2月", "3月", "4月", "5月", "6月", "7月", "8月", "9月", "10月", "11月", "12月"], "open": "フレームを開く：", "verified": "検証済み", "limits": "制限", "more": "詳細", "all": "すべてのシステム", "none": "この条件に合う記事はありません。", "failed": "devlog.json を読み込めませんでした。", "updated": "MIT ライセンス、更新 ", "ym": "{y}年{M}", "loadMore": "さらに表示"},
    'ko': {"status": {"done": "완료", "in-progress": "진행 중", "experimental": "실험적"}, "months": ["1월", "2월", "3월", "4월", "5월", "6월", "7월", "8월", "9월", "10월", "11월", "12월"], "open": "프레임 열기: ", "verified": "검증됨", "limits": "제한 사항", "more": "자세히", "all": "모든 시스템", "none": "조건에 맞는 글이 없습니다.", "failed": "devlog.json을 불러오지 못했습니다.", "updated": "MIT 라이선스, 업데이트 ", "ym": "{y}년 {M}", "loadMore": "더 보기"},
    'zh-CN': {"status": {"done": "已完成", "in-progress": "进行中", "experimental": "实验性"}, "months": ["1月", "2月", "3月", "4月", "5月", "6月", "7月", "8月", "9月", "10月", "11月", "12月"], "open": "打开画面：", "verified": "已验证", "limits": "限制", "more": "详情", "all": "全部系统", "none": "没有符合筛选条件的条目。", "failed": "无法加载 devlog.json。", "updated": "MIT 许可证，更新于 ", "ym": "{y}年{M}", "loadMore": "显示更多"}
  };
  var L = I18N[document.documentElement.lang] || I18N.en;
  var STATUS = L.status;
  var MONTHS = L.months;
  var state = { system: '', status: '', q: '' };
  var PAGE = 20;
  var data = null;   // {systems, chunks, entries: index rows {id, date, system, status, title}}
  var live = null;   // day -> hash of main's day file, once main differs from the publish
  var full = {};     // id -> full localized entry
  var days = {};     // day -> promise of its entries
  var shown = PAGE;  // entries of the current list to show
  var token = 0;     // the newest render; older async renders stop
  var cur = null;    // {list, gap, n, month} of the feed on screen
  var observer = null;

  function el(tag, attrs, children) {
    var n = document.createElement(tag);
    Object.keys(attrs || {}).forEach(function (k) {
      if (k === 'text') n.textContent = attrs[k];
      else if (k === 'class') n.className = attrs[k];
      else n.setAttribute(k, attrs[k]);
    });
    (children || []).forEach(function (c) { if (c) n.appendChild(c); });
    return n;
  }

  function systemName(id) {
    var s = data.systems.filter(function (x) { return x.id === id; })[0];
    return s ? s.name : id;
  }

  // Associate older posts with the new system without repeating them in the feed.
  function indexTopics() {
    var related = new Map();
    data.systems.forEach(function (s) {
      (s.relatedEntries || []).forEach(function (id) {
        if (!related.has(id)) related.set(id, new Set());
        related.get(id).add(s.id);
      });
    });
    data.entries.forEach(function (e) {
      e.topics = related.get(e.id) || new Set();
      e.topics.add(e.system);
    });
  }

  function matches(e) {
    if (state.system && !e.topics.has(state.system)) return false;
    if (state.status && e.status !== state.status) return false;
    if (state.q) {
      var f = full[e.id] || e;
      var hay = [f.title, f.summary, (f.body || []).join(' '), Array.from(e.topics, systemName).join(' ')].join(' ').toLowerCase();
      if (hay.indexOf(state.q) < 0) return false;
    }
    return true;
  }

  function day(m) {
    if (!days[m]) {
      var baked = fetch('devlog/' + m + '.json', { cache: 'no-cache' }).then(function (r) {
        if (!r.ok) throw new Error(r.status);
        return r.json();
      }).then(function (j) { return j.entries; });
      var p = baked;
      if (live && live[m] !== (data.chunks || {})[m] && window.AIV_LIVE_CHUNK) {
        p = baked.catch(function () { return []; }).then(function (b) {
          return window.AIV_LIVE_CHUNK(m, b).catch(function () { return baked; });
        });
      }
      days[m] = p.then(function (list) { list.forEach(function (e) { full[e.id] = e; }); });
      days[m].catch(function () { delete days[m]; });
    }
    return days[m];
  }
  function ensure(list) {
    var need = {};
    list.forEach(function (e) { if (!full[e.id]) need[e.date] = 1; });
    return Promise.all(Object.keys(need).map(day));
  }

  function media(e) {
    var list = e.media.slice(0, 4);
    var box = el('div', { class: 'entry-media n' + list.length });
    list.forEach(function (m) {
      var isVideo = /\.(mp4|webm)$/i.test(m.src);
      var inner = isVideo
        ? el('video', { src: m.src, controls: '', muted: '', playsinline: '', preload: 'metadata', 'aria-label': m.caption })
        : el('img', { src: m.src, alt: m.caption, loading: 'lazy' });
      if (isVideo) { box.appendChild(inner); return; }
      var b = el('button', { type: 'button', 'aria-label': L.open + m.caption }, [inner, el('span', { class: 'cap', text: m.caption })]);
      b.addEventListener('click', function () { openLightbox(m); });
      box.appendChild(b);
    });
    return box;
  }

  function entry(e) {
    var meta = el('div', { class: 'entry-meta' }, [
      el('span', { class: 'st st-' + e.status, text: STATUS[e.status] || e.status }),
      el('a', { class: 'entry-sys', href: 'devblog-' + e.system + '.html', text: systemName(e.system) }),
      el('time', { datetime: e.date, text: e.date }),
      e.branch ? el('span', { text: e.branch }) : null,
      e.commit ? el('span', { text: e.commit }) : null
    ]);
    var facts = el('dl', { class: 'facts-list' }, [
      el('div', {}, [el('dt', { text: L.verified }), el('dd', { text: e.verified })]),
      e.limits ? el('div', {}, [el('dt', { text: L.limits }), el('dd', { text: e.limits })]) : null
    ]);
    var details = el('details', {}, [el('summary', { text: L.more })]
      .concat((e.body || []).map(function (p) { return el('p', { text: p }); }))
      .concat([facts]));
    var links = (e.links || []).length ? el('div', { class: 'entry-links' }, e.links.map(function (l) {
      return el('a', { href: l.href, text: l.title });
    })) : null;
    return el('article', { class: 'entry', id: e.id }, [
      media(e),
      el('div', { class: 'entry-body' }, [meta, el('h2', { text: e.title }), el('p', { class: 'summary', text: e.summary }), details, links])
    ]);
  }

  function renderSystems() {
    var host = document.getElementById('systems');
    host.textContent = '';
    var counts = {};
    data.entries.forEach(function (e) {
      e.topics.forEach(function (id) { counts[id] = (counts[id] || 0) + 1; });
    });
    document.getElementById('stat-systems').textContent = Object.keys(counts).length;
    var all = [{ id: '', name: L.all }].concat(data.systems.filter(function (s) { return counts[s.id]; }));
    all.forEach(function (s) {
      var b = el('button', { class: 'sys', type: 'button', 'aria-pressed': String(state.system === s.id) }, [
        el('span', { text: s.name }), el('span', { class: 'count', text: String(s.id ? counts[s.id] : data.entries.length) })
      ]);
      b.addEventListener('click', function () { state.system = s.id; sync(); });
      host.appendChild(b);
    });
  }

  function renderFeed() {
    var my = ++token;
    var feed = document.getElementById('feed');
    if (observer) { observer.disconnect(); observer = null; }
    return (state.q ? ensure(data.entries) : Promise.resolve()).then(function () {
      if (my !== token) return;
      var list = data.entries.filter(matches);
      feed.textContent = '';
      cur = null;
      if (!list.length) { feed.appendChild(el('p', { class: 'empty', text: L.none })); ready(feed); return; }
      var gap = el('div', { style: 'display:flex;flex-direction:column;gap:20px' });
      feed.appendChild(gap);
      cur = { list: list, gap: gap, n: 0, month: '' };
      return appendPage(my);
    });
  }

  function appendPage(my) {
    var slice = cur.list.slice(cur.n, shown);
    // a day that fails to load is skipped; the rest of the page still shows
    return ensure(slice).catch(function () {}).then(function () {
      if (my !== token) return;
      slice.forEach(function (ix) {
        var e = full[ix.id];
        if (!e) return;
        var m = e.date.slice(0, 7);
        if (m !== cur.month) {
          cur.month = m;
          var mn = MONTHS[+m.slice(5, 7) - 1], yr = m.slice(0, 4);
          cur.gap.appendChild(el('h2', { class: 'month', text: L.ym ? L.ym.replace('{y}', yr).replace('{M}', mn) : mn + ' ' + yr }));
        }
        cur.gap.appendChild(entry(e));
      });
      cur.n += slice.length;
      moreButton(my);
      ready(document.getElementById('feed'));
    });
  }

  // "Show more" under the list; it also loads by itself when scrolled near.
  function moreButton(my) {
    var feed = document.getElementById('feed');
    var old = document.getElementById('more-wrap');
    if (old) old.parentNode.removeChild(old);
    if (observer) { observer.disconnect(); observer = null; }
    var rest = cur.list.length - cur.n;
    if (rest <= 0) return;
    var b = el('button', { class: 'btn btn-line', type: 'button', id: 'more', 'data-rest': String(rest),
      text: L.loadMore + ' (' + rest + ')' });
    var busy = false;
    function more() {
      if (busy || my !== token) return;
      busy = true;
      b.disabled = true;
      shown = cur.n + PAGE;
      appendPage(my);
    }
    b.addEventListener('click', more);
    feed.appendChild(el('p', { class: 'ln-more dl-more', id: 'more-wrap' }, [b]));
    if (window.IntersectionObserver) {
      observer = new IntersectionObserver(function (es) { if (es[0].isIntersecting) more(); }, { rootMargin: '600px 0px' });
      observer.observe(b);
    }
  }

  function ready(feed) { feed.setAttribute('data-ready', String(++ready.n)); }
  ready.n = 0;

  function sync() {
    document.querySelectorAll('.filter').forEach(function (b) { b.setAttribute('aria-pressed', String(b.dataset.status === state.status)); });
    var h = state.system ? '#system=' + state.system : ' ';
    if (location.hash !== h.trim()) history.replaceState(null, '', h === ' ' ? location.pathname : h);
    shown = PAGE;
    renderSystems();
    renderFeed();
  }

  function openLightbox(m) {
    var lb = document.getElementById('lightbox');
    document.getElementById('lb-img').src = m.src;
    document.getElementById('lb-img').alt = m.caption;
    document.getElementById('lb-cap').textContent = m.caption;
    lb.classList.add('open');
    document.getElementById('lb-close').focus();
  }
  function closeLightbox() { document.getElementById('lightbox').classList.remove('open'); }
  document.getElementById('lb-close').addEventListener('click', closeLightbox);
  document.getElementById('lightbox').addEventListener('click', function (ev) { if (ev.target.id === 'lightbox') closeLightbox(); });
  document.getElementById('lightbox').addEventListener('keydown', function (ev) { if (ev.key === 'Escape') closeLightbox(); });

  document.querySelectorAll('.filter').forEach(function (b) {
    b.addEventListener('click', function () { state.status = b.dataset.status; sync(); });
  });
  document.getElementById('q').addEventListener('input', function (ev) { state.q = ev.target.value.trim().toLowerCase(); shown = PAGE; renderFeed(); });

  function stats() {
    indexTopics();
    document.getElementById('stat-entries').textContent = data.entries.length;
    document.getElementById('stat-date').textContent = data.entries.length ? data.entries[0].date.slice(5).split('-').reverse().join('.') : '—';
  }
  // Enough pages to include the entry of a #<entry-id> link.
  function reach(id) {
    for (var i = 0; i < data.entries.length; i++) {
      if (data.entries[i].id === id) { shown = Math.max(shown, Math.ceil((i + 1) / PAGE) * PAGE); return true; }
    }
    return false;
  }
  function failed() { document.getElementById('feed').textContent = L.failed; }

  fetch('devlog.json', { cache: 'no-cache' }).then(function (r) { return r.json(); }).then(function (json) {
    data = json;
    var m = /^#system=([a-z0-9-]+)$/.exec(location.hash);
    if (m) state.system = m[1];
    stats();
    document.getElementById('generated').textContent = L.updated + data.generated.slice(0, 10);
    var entryId = m ? '' : decodeURIComponent(location.hash.slice(1));
    if (entryId) reach(entryId);
    renderSystems();
    var first = renderFeed().then(function () {
      var target = entryId && document.getElementById(entryId);
      if (target) target.scrollIntoView();
    });
    // Entries added in main after the last publish (site/live.js); the baked list stays on failure.
    if (window.AIV_LIVE_INDEX) {
      Promise.all([window.AIV_LIVE_INDEX(), first]).then(function (r) {
        var fresh = r[0];
        if (!fresh) return;
        data.entries = fresh.entries;
        if (fresh.systems) data.systems = fresh.systems;
        live = fresh.chunks;
        days = {};
        full = {};
        stats();
        if (entryId) reach(entryId);
        var y = window.scrollY;
        renderSystems();
        return renderFeed().then(function () {
          window.scrollTo(0, y);
          var t2 = entryId && y === 0 && document.getElementById(entryId);
          if (t2) t2.scrollIntoView();
          document.getElementById('feed').setAttribute('data-live', '1');
        });
      }).catch(function () {});
    }
    first.catch(failed);
  }).catch(failed);
})();
