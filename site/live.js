// AIVERSE live lists: the pages are baked at publish time (first paint, search engines, offline
// fallback). Here the browser reads docs/devlog/live/*.json from main and, when they changed since
// the publish, re-renders the upcoming releases, the roadmap and the devlog. Markup mirrors
// tools/site/render.py (roadmap_lines, roadmap_page, releases_page); tests/site_live_parity.py keeps
// the two in step. Any failure leaves the baked page as it is. ?live=0 turns it off.
(function () {
  'use strict';
  var C = window.AIV_LIVE;
  if (!C || /[?&]live=0\b/.test(location.search) || !window.fetch) return;
  var T = C.T;
  var COLORS = ['#2F6FB0', '#3F8A55', '#1F8A9E', '#7A4FB0', '#B0562F', '#B0407A', '#C08A1E', '#8A4B26', '#C0392B', '#4B5E8A'];

  function esc(s) {
    return String(s == null ? '' : s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;').replace(/'/g, '&#x27;');
  }
  function fmt(s, args) { return String(s).replace(/\{(\w+)\}/g, function (m, k) { return k in args ? args[k] : m; }); }
  function suffix(lang) { var p = lang.split('-'); return p[0].charAt(0).toUpperCase() + p[0].slice(1) + (p[1] ? p[1].toUpperCase() : ''); }
  function loc(o, k) {
    if (C.lang === 'ru') return o[k];
    var ks = [k + suffix(C.lang), k + 'En'];
    for (var i = 0; i < ks.length; i++) if (o[ks[i]]) return o[ks[i]];
    return o[k];
  }
  function fmtDate(iso) {
    var p = iso.split('-'), y = p[0], m = p[1], d = p[2];
    if (C.lang === 'ru') return (+d) + '.' + m + '.' + y;
    if (T.dateFmt) return fmt(T.dateFmt, { y: y, m: +m, mm: m, d: +d, M: T.months[+m - 1] });
    return T.months[+m - 1].slice(0, 3) + ' ' + (+d) + ', ' + y;
  }
  function fmtTarget(t) {
    if (!t) return T.noTarget;
    if (t.indexOf('.') >= 0) return fmt(T.targetVer, { v: t });
    var p = t.split('-');
    return T.months[+p[1] - 1] + ' ' + p[0];
  }
  function status(st) { return { 'done': T.stDone, 'in-progress': T.stProgress, 'planned': T.stPlanned }[st]; }
  // Python round(): halves go to the even neighbour.
  function pyRound(x) { var f = Math.floor(x), r = x - f; return r > 0.5 ? f + 1 : r < 0.5 ? f : (f % 2 ? f + 1 : f); }
  // Python '%.2f' on exact halves rounds to even; toFixed rounds them up.
  function fixed2(x) {
    var v = x * 100, f = Math.floor(v);
    if (v - f === 0.5) return ((f % 2 ? f + 1 : f) / 100).toFixed(2);
    return x.toFixed(2);
  }
  function sortedRoadmap(items) {
    var order = { 'done': 0, 'in-progress': 1, 'planned': 2 };
    return items.map(function (it, i) { return [it, i]; }).sort(function (a, b) {
      var x = order[a[0].status] - order[b[0].status];
      if (x) return x;
      var ka = a[0].date || a[0].target || '9999', kb = b[0].date || b[0].target || '9999';
      return ka < kb ? -1 : ka > kb ? 1 : a[1] - b[1];
    }).map(function (p) { return p[0]; });
  }
  function lineColor(s, list) {
    var ids = list.map(function (f) { return f.id; }), i = ids.indexOf(s.id);
    return s.color || COLORS[(i >= 0 ? i : ids.length) % COLORS.length];
  }

  // ---- render.py roadmap_lines (main page)
  function roadmapLines(flagships) {
    var rows = flagships.map(function (s) {
      var rm = sortedRoadmap(s.roadmap || []), n = rm.length, now = n;
      for (var k = 0; k < n; k++) if (rm[k].status !== 'done') { now = k; break; }
      var col = lineColor(s, flagships), sts = '', labels = '';
      rm.forEach(function (it, i) {
        var x = 3 + 94 * i / Math.max(n - 1, 1), title = loc(it, 'title'), st = it.status;
        var cls = st === 'done' ? 'done' : (st === 'in-progress' ? 'cur' : 'plan');
        sts += '<span class="ln-st ln-' + cls + '" style="left:' + fixed2(x) + '%" title="' + esc(title) + '"><i></i></span>';
        if (i === now) {
          var prefix = st === 'in-progress' ? T.rmNow : status(st);
          labels += '<span class="ln-caption ln-caption-current">' + esc(prefix) + ': ' + esc(title) + '</span>';
        } else if (st !== 'done' && i === now + 1) {
          labels += '<span class="ln-caption ln-caption-next">' + esc(T.nnNext) + ': ' + esc(title) + '</span>';
        } else if (i === 0) {
          labels += '<span class="ln-caption ln-caption-start">' + esc(title) + '</span>';
        }
      });
      var xn = now < n ? 3 + 94 * Math.min(now, n - 1) / Math.max(n - 1, 1) : 100;
      var done = rm.filter(function (it) { return it.status === 'done'; }).length;
      var captions = labels ? '<span class="ln-labels">' + labels + '</span>' : '';
      return '<a class="ln" href="roadmap.html#' + esc(s.id) + '" style="--c:' + col + ';--x:' + fixed2(xn) + '%;--intervals:' + Math.max(n - 1, 1) + '">' +
        '<span class="ln-n">' + esc(loc(s, 'name')) + '<small>' + esc(fmt(T.rmProgress, { d: done, n: n })) + '</small></span>' +
        '<span class="ln-visual"><span class="ln-track" aria-hidden="true"><span class="ln-rail"></span>' + sts + '</span>' + captions + '</span></a>';
    });
    return '<div class="ln-head"><div><p class="eyebrow">' + T.navRoadmap + '</p>' +
      '<h2 class="h2">' + T.lnTitle + '</h2></div><div class="ln-side"><p>' + T.lnLead + '</p>' +
      '<div class="ln-legend"><span><i class="lg-done"></i>' + T.lnDone + '</span><span><i class="lg-cur"></i>' + T.rmNow + '</span>' +
      '<span><i class="lg-plan"></i>' + T.lnAhead + '</span></div></div></div>' +
      '<div class="ln-list">' + rows.join('') + '</div>' +
      '<p class="ln-more"><a class="btn btn-line" href="roadmap.html">' + T.lnAll + ' →</a></p>';
  }

  // ---- render.py roadmap_page (roadmap.html)
  function roadmapPage(list) {
    var chips = '<button class="filter" type="button" data-sys="" aria-pressed="true">' + T.rmAll + '</button>' +
      list.map(function (s) { return '<button class="filter" type="button" data-sys="' + esc(s.id) + '" aria-pressed="false">' + esc(loc(s, 'name')) + '</button>'; }).join('');
    function item(it) {
      var text = loc(it, 'text');
      var when = it.status === 'done' ? fmtDate(it.date) : (it.target ? fmtTarget(it.target) : '');
      return '<li class=""><span class="nn-title">' + esc(loc(it, 'title')) + '</span>' +
        (text ? '<span class=nn-text>' + esc(text) + '</span>' : '') +
        (when ? '<time class=mono>' + esc(when) + '</time>' : '') + '</li>';
    }
    function openItems(items, css) {
      if (!items.length) return '<span class="nn-none">—</span>';
      function listing(group) {
        return '<ul class="' + css + '">' + group.map(item).join('') + '</ul>';
      }
      var visible = listing(items.slice(0, 2)), remaining = items.slice(2);
      if (!remaining.length) return visible;
      return visible + '<details class="nn-more"><summary>' + fmt(T.nnMore, { n: remaining.length }) +
        '</summary>' + listing(remaining) + '</details>';
    }
    var total = 0, doneAll = 0;
    var rows = list.map(function (s) {
      var rm = sortedRoadmap(s.roadmap);
      var done = rm.filter(function (it) { return it.status === 'done'; });
      var cur = rm.filter(function (it) { return it.status === 'in-progress'; });
      var plan = rm.filter(function (it) { return it.status === 'planned'; });
      total += s.roadmap.length; doneAll += done.length;
      var pct = rm.length ? pyRound(100 * done.length / rm.length) : 0;
      var last = done.length ? fmtDate(done[done.length - 1].date) : '—';
      var recent = done.slice(-2).reverse(), older = done.slice(0, Math.max(done.length - 2, 0)).reverse();
      var more = older.length ? '<details class="nn-more"><summary>' + fmt(T.nnMore, { n: older.length }) + '</summary>' +
        '<ul class="nn-done">' + older.map(item).join('') + '</ul></details>' : '';
      var href = (s.flagship || s.core) ? 'system-' + esc(s.id) + '.html' : 'devlog.html#system=' + esc(s.id);
      return '<section class="nn-row" id="' + esc(s.id) + '" data-sys="' + esc(s.id) + '" style="--c:' + lineColor(s, list) + '">' +
        '<div class="nn-sys"><span class="nn-ring" style="--p:' + pct + '"><i>' + done.length + '/' + rm.length + '</i></span>' +
        '<span><a class="nn-name" href="' + href + '">' + esc(loc(s, 'name')) + '</a>' +
        '<span class="nn-last">' + T.nnLast + ' ' + esc(last) + '</span></span></div>' +
        '<div class="nn-col" data-label="' + T.nnDone + '"><ul class="nn-done">' + recent.map(item).join('') + '</ul>' + more + '</div>' +
        '<div class="nn-col" data-label="' + T.rmNow + '">' + openItems(cur, 'nn-cur') + '</div>' +
        '<div class="nn-col" data-label="' + T.nnNext + '">' + openItems(plan, 'nn-plan') + '</div></section>';
    });
    return '<section class="dl-hero"><div><p class="eyebrow">' + T.rmEyebrow + '</p><h1>' + T.rmTitle + '</h1>' +
      '<p>' + T.rmLead + '</p></div>' +
      '<div class="dl-stats"><div><strong>' + list.length + '</strong><span>' + T.rmSystems + '</span></div>' +
      '<div><strong>' + doneAll + '/' + total + '</strong><span>' + T.rmItems + '</span></div></div></section>' +
      '<div class="dl-filters rm-filters" role="group" aria-label="' + T.rmFilter + '">' + chips + '</div>' +
      '<div class="nn-board"><div class="nn-head"><span>' + T.nnSystem + '</span><span>' + T.nnDone + '</span>' +
      '<span>' + T.rmNow + '</span><span>' + T.nnNext + '</span></div>' + rows.join('') + '</div>';
  }

  // ---- render.py releases_page, the upcoming releases (inner HTML of .rel-upcoming)
  function upcoming(d) {
    var latest = d.latest, ups = d.upcoming || [];
    var names = {}, pages = {};
    d.systems.forEach(function (s) { names[s.id] = loc(s, 'name'); if (s.flagship || s.core) pages[s.id] = 1; });
    function tag(sid) {
      var label = esc(names[sid] || sid);
      return pages[sid] ? '<a class="rm-sys" href="system-' + esc(sid) + '.html">' + label + '</a>' : '<span class="rm-sys">' + label + '</span>';
    }
    function plan(v) {
      var order = { 'done': 0, 'in-progress': 1, 'planned': 2 }, rows = [];
      d.systems.forEach(function (s) {
        (s.roadmap || []).forEach(function (it) { if (it.target === v) rows.push([s.id, it, rows.length]); });
      });
      rows.sort(function (a, b) { return (order[a[1].status] - order[b[1].status]) || (a[2] - b[2]); });
      if (!rows.length) return '';
      return '<ul class="rel-next-list rel-plan">' + rows.map(function (r) {
        return '<li><span class="rm-meta"><span class="st st-' + r[1].status + '">' + status(r[1].status) + '</span>' +
          tag(r[0]) + '</span><span class="rel-plan-title">' + esc(loc(r[1], 'title')) + '</span></li>';
      }).join('') + '</ul>';
    }
    function summary(r) { var t = r ? loc(r, 'summary') : ''; return t ? '<p>' + esc(t) + '</p>' : ''; }
    var html = '';
    if (latest) {
      var shipped = null;
      if (d.shipped) { shipped = {}; d.shipped.forEach(function (id) { shipped[id] = 1; }); }
      var fresh = d.entries.filter(function (e) { return shipped ? !shipped[e.id] : e.date > latest.date; });
      var items = fresh.slice(0, 12).map(function (e) {
        return '<li><span class="rm-meta"><span>' + fmtDate(e.date) + '</span>' + tag(e.system) + '</span>' +
          '<a href="devlog.html#' + esc(e.id) + '">' + esc(loc(e, 'title')) + '</a></li>';
      }).join('');
      var body = items ? '<ul class="rel-next-list">' + items + '</ul>' : '<p>' + T.relNextEmpty + '</p>';
      var more = fresh.length > 12 ? '<a class="rel-more" href="devlog.html">' + fmt(T.relNextAll, { n: fresh.length }) + '</a>' : '';
      var nxt = d.next ? ups[0] : null, planned = d.next ? plan(d.next) : '';
      html += '<section class="rel-next" id="next"><div class="rel-next-head"><h2>' +
        (d.next ? fmt(T.relNextTitleV, { v: esc(d.next) }) : T.relNextTitle) + '</h2>' + summary(nxt) + '</div>' +
        (planned ? '<h3 class="rel-sub">' + T.relPlanTitle + '</h3>' + planned : '') +
        '<h3 class="rel-sub">' + T.relMainTitle + '</h3>' +
        '<p class="rel-sub-lead">' + fmt(T.relNextLead, { v: esc(latest.version), d: fmtDate(latest.date) }) + '</p>' + body + more + '</section>';
    }
    ups.slice(d.next ? 1 : 0).forEach(function (r) {
      var planned = plan(r.version), text = summary(r);
      if (!planned && !text) return;
      html += '<section class="rel-next rel-later" id="next-' + esc(r.version) + '"><div class="rel-next-head"><h2>' +
        fmt(T.relLaterTitleV, { v: esc(r.version) }) + '</h2>' + text + '</div>' +
        (planned || '<p>' + T.relLaterEmpty + '</p>') + '</section>';
    });
    return html || null;
  }

  // ---- devlog entries, localized like build.py + render.py localized_entries
  function localEntries(raw, baked) {
    var known = {};
    (baked || []).forEach(function (e) { (e.media || []).forEach(function (m) { var i = m.src.indexOf('media/'); if (i >= 0) known[m.src.slice(i + 6)] = m.src; }); });
    return raw.map(function (e) {
      var o = {};
      Object.keys(e).forEach(function (k) { o[k] = e[k]; });
      ['title', 'summary', 'body', 'verified', 'limits'].forEach(function (k) { o[k] = loc(e, k); });
      o.media = (e.media || []).map(function (m) {
        return { src: known[m.src] || C.raw + m.src, caption: loc(m, 'caption') };
      });
      o.links = (e.links || []).map(function (l) {
        return { title: loc(l, 'title'), href: /^https:\/\//.test(l.href) ? l.href : C.blob + '/' + l.href };
      });
      return o;
    });
  }

  function sha(text) {
    if (!(window.crypto && crypto.subtle && window.TextEncoder)) return Promise.resolve('');
    return crypto.subtle.digest('SHA-256', new TextEncoder().encode(text)).then(function (b) {
      return Array.prototype.map.call(new Uint8Array(b), function (x) { return ('0' + x.toString(16)).slice(-2); }).join('');
    });
  }
  // Resolves to the parsed file when main differs from what this page was baked from, else null.
  function load(name) {
    return fetch(C.base + name, { cache: 'no-cache' }).then(function (r) {
      if (!r.ok) throw new Error(r.status);
      return r.text();
    }).then(function (text) {
      return sha(text).then(function (h) { return h && h === C.hash[name] && !C.force ? null : JSON.parse(text); });
    });
  }
  function swap(el, html) { if (el && html != null) { el.innerHTML = html; el.setAttribute('data-live', '1'); } }

  // The devlog index of main ({entries, chunks}) when it changed since the publish, else null.
  window.AIV_LIVE_INDEX = function () {
    return load('site.json').then(function (d) {
      if (!d) return null;
      var systems = d.systems.map(function (s) {
        return { id: s.id, name: loc(s, 'name'), relatedEntries: s.relatedEntries || [] };
      });
      return { systems: systems, chunks: d.chunks || {}, entries: d.entries.map(function (e) {
        return { id: e.id, date: e.date, system: e.system, status: e.status, title: loc(e, 'title') };
      }) };
    });
  };
  // Full entries of one day from main, localized; baked = the published entries of that day.
  window.AIV_LIVE_CHUNK = function (day, baked) {
    return fetch(C.base + 'entries/' + day + '.json', { cache: 'no-cache' }).then(function (r) {
      if (!r.ok) throw new Error(r.status);
      return r.json();
    }).then(function (d) { return localEntries(d.entries, baked); });
  };

  var rmSec = document.getElementById('roadmap');
  var rmPage = document.querySelector('.live-roadmap');
  var next = document.querySelector('.rel-upcoming');
  if (!(rmSec && rmSec.classList.contains('ln-sec')) && !rmPage && !next) return;
  load('site.json').then(function (d) {
    if (!d) return;
    if (rmSec && rmSec.classList.contains('ln-sec')) swap(rmSec, roadmapLines(d.systems.filter(function (s) { return s.flagship; })));
    if (rmPage) {
      swap(rmPage, roadmapPage(d.systems.filter(function (s) { return s.roadmap && s.roadmap.length; })));
      if (window.aivRoadmapFilter) window.aivRoadmapFilter();
    }
    if (next) swap(next, upcoming(d));
    document.dispatchEvent(new Event('aiv-live'));
  }).catch(function () { /* keep the baked lists */ });
})();
