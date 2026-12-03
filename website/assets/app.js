// SpotiPilot – interakcje strony / website interactions
(function () {
  const $ = (s, r = document) => r.querySelector(s);
  const $$ = (s, r = document) => [...r.querySelectorAll(s)];

  // ---------- języki: wszystkie teksty są w assets/i18n.js ----------
  const I18N = window.SP_I18N || { languages: {} }, LANGS = I18N.languages, CFG = window.SP_CONFIG || {};
  const store = { get() { try { return localStorage.getItem('sp-lang'); } catch (e) { return null; } },
                  set(v) { try { localStorage.setItem('sp-lang', v); } catch (e) { } } };
  function pickLang() {
    const q = new URLSearchParams(location.search).get('lang');
    const cands = [q, store.get(), ...(navigator.languages || [navigator.language || ''])].filter(Boolean).map(x => x.toLowerCase().slice(0, 2));
    return cands.find(c => LANGS[c]) || I18N.defaultLang || Object.keys(LANGS)[0];
  }
  let lang = pickLang();
  const t = k => { const L = LANGS[lang], F = LANGS[I18N.fallbackLang]; return (L && L.strings[k]) ?? (F && F.strings[k]) ?? ''; };
  function applyLang(code, save) {
    if (!LANGS[code]) return;
    lang = code; document.documentElement.lang = code;
    $$('[data-i18n]').forEach(el => { const v = t(el.dataset.i18n); if (v !== '') el.innerHTML = v; });
    $$('[data-i18n-attr]').forEach(el => el.dataset.i18nAttr.split(';').forEach(p => {
      const [attr, key] = p.split(':'); const v = t(key); if (v !== '') el.setAttribute(attr, v);
    }));
    $$('.lsw a').forEach(a => a.classList.toggle('on', a.dataset.lang === code));
    const pf = $('#pframe');
    if (pf) { const cur = (pf.dataset.cur || pf.dataset.panel || 'spotify'); pf.src = (LANGS[code].panel || 'panel/en/') + cur + '.html'; }
    if (save) {
      store.set(code);
      try { const u = new URL(location.href); u.searchParams.set('lang', code); history.replaceState(null, '', u); } catch (e) { }
    }
    document.dispatchEvent(new CustomEvent('sp:lang', { detail: code }));
  }
  // przełącznik języków budowany z listy w i18n.js
  const navUl = $('.nav ul'), cta = $('.nav .cta');
  if (navUl && Object.keys(LANGS).length > 1) {
    const li = document.createElement('li'); li.className = 'lsw';
    Object.entries(LANGS).forEach(([code, L]) => {
      const a = document.createElement('a'); a.href = '?lang=' + code; a.dataset.lang = code; a.hreflang = code;
      a.textContent = L.name || code.toUpperCase();
      a.onclick = e => { e.preventDefault(); applyLang(code, true); };
      li.appendChild(a);
    });
    navUl.insertBefore(li, cta ? cta.parentElement : null);
  }
  applyLang(lang, false);

  // ---------- linki do GitHuba (assets/config.js) ----------
  const gh = CFG.github || {}, ghOk = gh.user && !/YOUR-GITHUB/i.test(gh.user);
  const repoUrl = `https://github.com/${gh.user}/${gh.repo}`;
  const ghLinks = {
    repo: repoUrl,
    zip: `${repoUrl}/archive/refs/heads/${gh.branch || 'main'}.zip`,
    bin: `${repoUrl}/raw/${gh.branch || 'main'}/release/SpotifyPilot.bin`
  };
  $$('[data-gh]').forEach(a => {
    if (ghOk) a.href = ghLinks[a.dataset.gh];
    else { a.href = '#'; a.addEventListener('click', e => { e.preventDefault(); alertless(a); }); }
  });
  $$('[data-gh-text]').forEach(el => el.textContent = ghOk ? repoUrl.replace('https://', '') : 'github.com/…');
  function alertless(a) { a.title = t('js.gh_missing'); a.classList.add('nolink'); setTimeout(() => a.classList.remove('nolink'), 1200); }

  // menu mobilne
  $('.burger').onclick = () => $('.nav ul').classList.toggle('open');
  $$('.nav ul a').forEach(a => a.addEventListener('click', () => $('.nav ul').classList.remove('open')));

  // podświetlenie aktywnej sekcji
  const links = $$('.nav ul a[href^="#"]:not(.cta)');
  const secIO = new IntersectionObserver(es => es.forEach(e => {
    if (e.isIntersecting) links.forEach(l => l.classList.toggle('on', l.getAttribute('href') === '#' + e.target.id));
  }), { rootMargin: '-45% 0px -50% 0px' });
  $$('section[id]').forEach(s => secIO.observe(s));

  // pojawianie się elementów + animacje wykresów
  const io = new IntersectionObserver(es => es.forEach(e => {
    if (!e.isIntersecting) return;
    e.target.classList.add('in');
    $$('.bars', e.target).forEach(b => {
      const max = +b.dataset.max;
      $$('i[data-v]', b).forEach(i => i.style.width = Math.max(1.5, +i.dataset.v / max * 100) + '%');
    });
    $$('.anim-w', e.target).forEach(r => {
      const w = +r.dataset.w, t0 = performance.now(), d = w > 100 ? 1600 : 250;
      (function step(t) { const k = Math.min(1, (t - t0) / d); r.setAttribute('width', w * (1 - Math.pow(1 - k, 3))); if (k < 1) requestAnimationFrame(step); })(t0);
    });
    io.unobserve(e.target);
  }), { threshold: .15 });
  $$('.reveal').forEach(el => io.observe(el));

  // ---------- demo ekranu pilota (hero + sekcja Sterowanie) ----------
  const tracks = [
    { t: 'js.track1_title', a: 'js.track1_artist', art: 'url(#art1)', c: '#1DB954' },
    { t: 'js.track2_title', a: 'js.track2_artist', art: 'url(#art2)', c: '#F5C542' }
  ];
  const E = 'cubic-bezier(.2,.8,.2,1)';
  function makeDemo(dev) {
    const svg = dev.querySelector('svg'), screens = $$('.screen-demo', dev), q = s => $(s, dev);
    const toast = q('.toast'), ttext = q('.ttext'), finger = q('.finger');
    let ti = 0, toastT, volT, timers = [], playing = true, el = 129;
    svg.style.transition = 'transform .3s ' + E;
    $$('.coverg,.txtg,.heart,.finger,.mrows,.mrows2,.volb,.hwbtn rect', dev).forEach(n => { n.style.transformBox = 'fill-box'; n.style.transformOrigin = 'center'; });
    const later = (f, ms) => timers.push(setTimeout(f, ms));
    const show = n => screens.forEach(s => { s.style.transition = 'opacity .3s'; s.style.opacity = s.dataset.s === n ? 1 : 0; });
    function flash(msg) {
      ttext.textContent = msg; toast.style.transition = 'opacity .2s'; toast.style.opacity = 1;
      clearTimeout(toastT); toastT = setTimeout(() => toast.style.opacity = 0, 1400);
    }
    function tap(x, y) {
      finger.setAttribute('cx', x); finger.setAttribute('cy', y);
      finger.animate([{ opacity: 0, transform: 'scale(1.6)' }, { opacity: 1, transform: 'scale(1)', offset: .4 }, { opacity: 0, transform: 'scale(.8)' }], { duration: 520, easing: 'ease-out' });
    }
    function swipe(dir) {   // dir -1 = w lewo
      finger.setAttribute('cx', 220); finger.setAttribute('cy', 180);
      finger.animate([{ opacity: 0, transform: `translateX(${-dir * 90}px)` }, { opacity: 1, offset: .2 }, { opacity: 1, offset: .75 }, { opacity: 0, transform: `translateX(${dir * 90}px)` }], { duration: 650, easing: 'ease-in-out' });
    }
    function press(el2) {
      el2.animate([{ transform: 'scale(1)' }, { transform: 'scale(.86)' }, { transform: 'scale(1)' }], { duration: 260, easing: 'ease-out' });
    }
    function setPlay(p) {
      playing = p; q('.ipause').style.opacity = p ? 1 : 0; q('.iplay').style.opacity = p ? 0 : 1;
    }
    function setTrack(i) {
      const tr = tracks[i];
      q('.stitle').textContent = t(tr.t); q('.sartist').textContent = t(tr.a);
      q('.sart').setAttribute('fill', tr.art); q('.sart-motif').style.opacity = i ? 0 : 1;
      el = 0; dev.style.setProperty('--accent', tr.c);
      q('.likebadge').style.opacity = 0;   // nowy utwór – jeszcze nie polubiony
    }
    function changeTrack(dir) {
      const out = [{ transform: 'translateX(0)', opacity: 1 }, { transform: `translateX(${dir * 70}px)`, opacity: 0 }];
      const inn = [{ transform: `translateX(${-dir * 70}px)`, opacity: 0 }, { transform: 'translateX(0)', opacity: 1 }];
      ['.coverg', '.txtg'].forEach(s => q(s).animate(out, { duration: 160, easing: 'ease-in', fill: 'forwards' }));
      later(() => {
        ti = 1 - ti; setTrack(ti);
        ['.coverg', '.txtg'].forEach(s => q(s).animate(inn, { duration: 240, easing: E, fill: 'forwards' }));
      }, 160);
    }
    function reset() {
      timers.forEach(clearTimeout); timers = []; clearInterval(volT); svg.style.transform = '';
      q('.heart').style.opacity = 0; q('.mrows').getAnimations().forEach(a => a.cancel());
      q('.mrows').style.opacity = 1; q('.mrows2').style.opacity = 0; q('.mtitle').textContent = t('hero.menu');
    }
    function volDemo() {
      show('vol');
      const arc = q('.varc'), num = q('.vnum'), C = 829;
      let v = 40, dir = 1;
      volT = setInterval(() => {
        v += dir * 5; if (v >= 85 || v <= 30) dir = -dir;
        arc.setAttribute('stroke-dashoffset', C * (1 - v / 100)); num.textContent = v + '%';
        svg.style.transform = `rotate(${(v - 57) / 2.4}deg)`;
      }, 300);
    }
    // postęp utworu i zegar
    setInterval(() => {
      if (playing) el = (el + 1) % 175;
      q('.sprog').setAttribute('width', Math.max(5, 184 * el / 175));
      q('.selap').textContent = Math.floor(el / 60) + ':' + String(el % 60).padStart(2, '0');
      const d = new Date(); q('.ctime').textContent = String(d.getHours()).padStart(2, '0') + ':' + String(d.getMinutes()).padStart(2, '0');
    }, 1000);
    document.addEventListener('sp:lang', () => { const tr = tracks[ti]; q('.stitle').textContent = t(tr.t); q('.sartist').textContent = t(tr.a); });
    return function gesture(g) {
      reset();
      if (g === 'play') {
        show('play'); tap(220, 350); press(q('.bplay')); setPlay(false); flash(t('js.paused'));
        later(() => { tap(220, 350); press(q('.bplay')); setPlay(true); flash(t('js.playing')); }, 1600);
      } else if (g === 'next') {
        show('play'); swipe(-1); later(() => { changeTrack(-1); flash(t('js.next')); }, 300);
        later(() => { tap(312, 350); press(q('.bnext')); changeTrack(-1); flash(t('js.next')); }, 1900);
      } else if (g === 'vol') volDemo();
      else if (g === 'vslider') {   // przycisk głośności → duży suwak z procentem
        show('play'); tap(328, 166); press(q('.volb'));
        const setV = v => {
          q('.vsfill').setAttribute('width', Math.max(34, 272 * v / 100));
          q('.vsknob').setAttribute('cx', 84 + 17 + (272 - 34) * v / 100);
          q('.vsnum').textContent = v + '%';
        };
        setV(48);
        later(() => show('vslider'), 280);
        later(() => {
          finger.setAttribute('cx', 84 + 17 + 238 * .48); finger.setAttribute('cy', 279);
          finger.animate([{ opacity: 0, transform: 'translateX(0)' }, { opacity: 1, offset: .15 }, { opacity: 1, transform: 'translateX(74px)', offset: .85 }, { opacity: 0, transform: 'translateX(74px)' }], { duration: 1100, easing: 'ease-in-out' });
          let v = 48; volT = setInterval(() => { v += 3; if (v >= 78) { v = 78; clearInterval(volT); } setV(v); }, 60);
        }, 700);
        later(() => { tap(270, 346); setV(83); }, 2300);
        later(() => show('play'), 3600);
      }
      else if (g === 'like') {
        show('play'); tap(220, 166); later(() => tap(220, 166), 180);
        const h = q('.heart'); h.style.opacity = 1;
        h.animate([{ transform: 'scale(.2)', opacity: 0 }, { transform: 'scale(1.2)', opacity: 1, offset: .45 }, { transform: 'scale(1)', opacity: 1, offset: .7 }, { transform: 'scale(1.05)', opacity: 0 }], { duration: 1200, easing: 'ease-out', fill: 'forwards' });
        flash(t('js.liked')); later(() => q('.likebadge').style.opacity = 1, 500);
      } else if (g === 'menu') {
        show('play'); tap(112, 166); press(q('.menub'));
        later(() => {
          show('menu');
          q('.mrows').animate([{ transform: 'translateY(30px)', opacity: 0 }, { transform: 'translateY(0)', opacity: 1 }], { duration: 350, easing: E, fill: 'forwards' });
        }, 280);
        later(() => tap(220, 154), 1500);   // wejście w „Teraz gra ›”
        later(() => {
          q('.mrows').style.opacity = 0; q('.mtitle').textContent = t('hero.now_title');
          const m2 = q('.mrows2'); m2.style.opacity = 1;
          m2.animate([{ transform: 'translateX(40px)', opacity: 0 }, { transform: 'translateX(0)', opacity: 1 }], { duration: 300, easing: E });
        }, 1750);
      } else if (g === 'hw') {
        show('play');
        const bs = $$('.hwbtn rect', dev), msg = [t('js.boot'), t('js.key'), t('js.pwr')];
        bs.forEach((b, i) => later(() => {
          b.animate([{ transform: 'translateY(0)' }, { transform: 'translateY(7px)' }, { transform: 'translateY(0)' }], { duration: 300, easing: 'ease-out' });
          flash(msg[i]);
        }, i * 1100));
      } else show(g);
    };
  }
  const hero = $('#device');
  const clone = hero.cloneNode(true); clone.id = ''; clone.classList.remove('float'); clone.classList.add('reveal');
  $('#devSlot').appendChild(clone); io.observe(clone);
  const heroG = makeDemo(hero), sideG = makeDemo(clone);
  $$('.gb').forEach(b => b.onclick = () => { $$('.gb').forEach(x => x.classList.toggle('on', x === b)); sideG(b.dataset.g); });

  // automatyczna prezentacja w hero
  const seq = ['play', 'next', 'like', 'vol', 'vslider', 'menu', 'hw', 'clock'];
  let si = 0;
  setTimeout(() => heroG('play'), 600);
  setInterval(() => { si = (si + 1) % seq.length; heroG(seq[si]); }, 4200);

  // ---------- instrukcja: zakładki ----------
  $$('#itabs button').forEach(b => b.onclick = () => {
    $$('#itabs button').forEach(x => x.classList.toggle('on', x === b));
    $$('#instrukcja .pane').forEach(p => p.classList.toggle('on', p.id === b.dataset.p));
  });

  // ---------- podgląd prawdziwego panelu WWW ----------
  const pf = $('#pframe');
  addEventListener('message', e => { if (e.data && e.data.spPanel) { pf.dataset.cur = e.data.spPanel; $('#purl').textContent = 'http://192.168.1.57/?t=' + e.data.spPanel; } });
})();
