#pragma once

#include <string>

namespace ytm {

// Injected into music.youtube.com to synchronize playback state, queue, playlists, and search results
inline constexpr const char* kYtmBridgeScriptPart1 = R"JS(
(function() {
  if (window.__overgridYtmBridgeInstalled) return;
  window.__overgridYtmBridgeInstalled = true;

  // 1. Neutralize beforeunload dialogs completely so background navigation never prompts "Leave page?"
  try {
    const origAddEL = EventTarget.prototype.addEventListener;
    EventTarget.prototype.addEventListener = function(type, listener, options) {
      if (type === 'beforeunload') return;
      return origAddEL.call(this, type, listener, options);
    };
    Object.defineProperty(window, 'onbeforeunload', {
      configurable: true,
      get() { return null; },
      set() {}
    });
  } catch (e) {}

  let pendingAutoPlay = false;
  let pendingShuffle = false;
  let autoPlayTimer = null;
  let lastSnapshotJson = '';
  let cachedAccountPlaylists = [];
  let lastPlaylistFetchMs = 0;
  let playlistFetchInFlight = false;
  let wasSignedIn = false;

  function getVideo() {
    return document.querySelector('video.html5-main-video') || document.querySelector('video');
  }

  function getPlayerBar() {
    return document.querySelector('ytmusic-player-bar');
  }

  function txt(el) {
    return el ? (el.textContent || '').trim() : '';
  }

  function runsText(obj) {
    if (!obj) return '';
    if (typeof obj.simpleText === 'string') return obj.simpleText.trim();
    if (Array.isArray(obj.runs)) return obj.runs.map(r => (r && r.text) ? r.text : '').join('').trim();
    return '';
  }

  function pickThumb(thumbs) {
    if (!Array.isArray(thumbs) || thumbs.length === 0) return '';
    let best = thumbs[0];
    for (const t of thumbs) {
      if (!t || !t.url) continue;
      const w = t.width || 0;
      const bw = (best && best.width) || 0;
      if (w >= 100 && w <= 320) {
        if (bw < 100 || bw > 320 || w > bw) best = t;
      } else if (bw < 100 && w > bw) {
        best = t;
      }
    }
    return (best && best.url) ? best.url : '';
  }

  function validImgSrc(img) {
    if (!img) return '';
    const s = img.currentSrc || img.src || img.getAttribute('src') || '';
    if (!s || s.startsWith('data:image/gif')) return '';
    return s;
  }

  function getCookie(name) {
    const parts = (document.cookie || '').split(';');
    for (const p of parts) {
      const idx = p.indexOf('=');
      if (idx <= 0) continue;
      if (p.slice(0, idx).trim() === name) {
        return decodeURIComponent(p.slice(idx + 1).trim());
      }
    }
    return '';
  }

  async function sha1Hex(str) {
    const data = new TextEncoder().encode(str);
    const buf = await crypto.subtle.digest('SHA-1', data);
    return Array.from(new Uint8Array(buf)).map(b => b.toString(16).padStart(2, '0')).join('');
  }

  async function buildSapisidAuth() {
    if (!window.crypto || !window.crypto.subtle) return '';
    const origin = 'https://music.youtube.com';
    const ts = Math.floor(Date.now() / 1000);
    const sapisid = getCookie('SAPISID') || getCookie('__Secure-3PAPISID');
    const sapisid1p = getCookie('__Secure-1PAPISID');
    const sapisid3p = getCookie('__Secure-3PAPISID');
    const parts = [];
    if (sapisid) parts.push('SAPISIDHASH ' + ts + '_' + await sha1Hex(ts + ' ' + sapisid + ' ' + origin));
    if (sapisid1p) parts.push('SAPISID1PHASH ' + ts + '_' + await sha1Hex(ts + ' ' + sapisid1p + ' ' + origin));
    if (sapisid3p) parts.push('SAPISID3PHASH ' + ts + '_' + await sha1Hex(ts + ' ' + sapisid3p + ' ' + origin));
    return parts.join(' ');
  }

  async function innertubePost(endpoint, payload) {
    const cfg = window.ytcfg;
    if (!cfg || typeof cfg.get !== 'function') return null;
    const apiKey = cfg.get('INNERTUBE_API_KEY');
    const context = cfg.get('INNERTUBE_CONTEXT');
    if (!apiKey || !context) return null;

    const headers = {
      'Content-Type': 'application/json',
      'X-Origin': 'https://music.youtube.com',
      'X-Goog-AuthUser': String(cfg.get('SESSION_INDEX') || '0'),
      'X-YouTube-Client-Name': '67',
      'X-YouTube-Client-Version': String(cfg.get('INNERTUBE_CLIENT_VERSION') || '1.20240101.01.00')
    };
    const visitor = cfg.get('VISITOR_DATA');
    if (visitor) headers['X-Goog-Visitor-Id'] = visitor;
    const delegated = cfg.get('DELEGATED_SESSION_ID');
    if (delegated) headers['X-Goog-PageId'] = delegated;

    const auth = await buildSapisidAuth();
    if (auth) headers['Authorization'] = auth;

    const body = Object.assign({ context }, payload);
    const resp = await fetch('/youtubei/v1/' + endpoint + '?key=' + encodeURIComponent(apiKey) + '&prettyPrint=false', {
      method: 'POST',
      credentials: 'include',
      headers,
      body: JSON.stringify(body)
    });
    if (!resp.ok) return null;
    return await resp.json();
  }

  function walkObjects(node, fn) {
    if (!node || typeof node !== 'object') return;
    if (Array.isArray(node)) {
      for (let i = 0; i < node.length; i++) walkObjects(node[i], fn);
      return;
    }
    fn(node);
    for (const k in node) {
      if (Object.prototype.hasOwnProperty.call(node, k)) {
        const v = node[k];
        if (v && typeof v === 'object') walkObjects(v, fn);
      }
    }
  }

  function parseLikeStatus(bar) {
    if (!bar) return 'INDIFFERENT';
    const likeRenderer = bar.querySelector('ytmusic-like-button-renderer');
    if (likeRenderer) {
      const attr = (likeRenderer.getAttribute('like-status') || '').toUpperCase();
      if (attr === 'LIKE' || attr === 'DISLIKE' || attr === 'INDIFFERENT') return attr;
      const likeBtn = likeRenderer.querySelector('yt-button-shape.like button, #button-shape-like button, [aria-label*="Нравится"], [aria-label*="Like"]');
      if (likeBtn && likeBtn.getAttribute('aria-pressed') === 'true') return 'LIKE';
      const dislikeBtn = likeRenderer.querySelector('yt-button-shape.dislike button, #button-shape-dislike button, [aria-label*="Не нравится"], [aria-label*="Dislike"]');
      if (dislikeBtn && dislikeBtn.getAttribute('aria-pressed') === 'true') return 'DISLIKE';
    }
    return 'INDIFFERENT';
  }

  function parseRepeatMode(bar) {
    if (!bar) return 'NONE';
    const rep = (bar.getAttribute('repeat-mode_') || bar.getAttribute('repeat-mode') || '').toUpperCase();
    if (rep === 'ALL' || rep === 'ONE' || rep === 'NONE') return rep;
    const btn = bar.querySelector('tp-yt-paper-icon-button.repeat, .repeat button');
    if (btn) {
      const lbl = (btn.getAttribute('title') || btn.getAttribute('aria-label') || '').toLowerCase();
      if (lbl.includes('one') || lbl.includes('одного') || lbl.includes('одну')) return 'ONE';
      if (lbl.includes('all') || lbl.includes('все') || lbl.includes('плейлист')) return 'ALL';
    }
    return 'NONE';
  }

  function parseShuffle(bar) {
    if (!bar) return false;
    const btn = bar.querySelector('tp-yt-paper-icon-button.shuffle, .shuffle button');
    if (!btn) return false;
    return btn.getAttribute('aria-pressed') === 'true' || btn.classList.contains('active');
  }

  function parseSignedIn() {
    try {
      const cfg = window.ytcfg;
      if (cfg && typeof cfg.get === 'function') {
        const loggedIn = cfg.get('LOGGED_IN');
        if (loggedIn === true || loggedIn === 'true') return true;
        if (loggedIn === false || loggedIn === 'false') return false;
      }
    } catch (e) {}
    const signInBtn = document.querySelector('a.sign-in-link, ytmusic-nav-bar a[href*="ServiceLogin"], ytmusic-nav-bar [aria-label*="Войти"], ytmusic-nav-bar [aria-label*="Sign in"]');
    if (signInBtn && signInBtn.offsetParent !== null) return false;
    const avatar = document.querySelector('ytmusic-settings-button img, #avatar-btn img, ytmusic-nav-bar img.yt-img-shadow');
    if (avatar) return true;
    return !!(getCookie('SAPISID') || getCookie('__Secure-3PAPISID'));
  }
)JS";

inline constexpr const char* kYtmBridgeScriptPart1b = R"JS(
  function getQueueController() {
    const q = document.querySelector('#queue') || document.querySelector('ytmusic-player-queue');
    let store = null;
    try {
      store = (q && q.queue && q.queue.store && q.queue.store.store) ||
              (q && q.store && q.store.store) ||
              (q && q.store && typeof q.store.getState === 'function' ? q.store : null);
    } catch (e) {}
    return { q, store };
  }

  function extractQueue() {
    // 1. Primary: read directly from YouTube Music's live Redux queue store (1:1 index alignment with REMOVE_ITEM/SET_INDEX!)
    try {
      const { store } = getQueueController();
      const rawItems = store && typeof store.getState === 'function'
        ? (store.getState().queue && store.getState().queue.items)
        : null;
      if (Array.isArray(rawItems) && rawItems.length > 0) {
        const out = [];
        for (let i = 0; i < rawItems.length && out.length < 100; i++) {
          const it = rawItems[i];
          const r = it && (
            it.playlistPanelVideoRenderer ||
            (it.playlistPanelVideoWrapperRenderer &&
             it.playlistPanelVideoWrapperRenderer.primaryRenderer &&
             it.playlistPanelVideoWrapperRenderer.primaryRenderer.playlistPanelVideoRenderer)
          );
          if (!r) continue;
          const title = runsText(r.title);
          if (!title) continue;
          const artist = runsText(r.shortBylineText || r.longBylineText);
          const duration = runsText(r.lengthText);
          const thumb = pickThumb(r.thumbnail && r.thumbnail.thumbnails);
          const vid = r.videoId || (r.navigationEndpoint && r.navigationEndpoint.watchEndpoint && r.navigationEndpoint.watchEndpoint.videoId) || '';
          out.push({
            index: i,
            title,
            artist,
            duration,
            thumbnailUrl: thumb,
            isSelected: !!r.selected,
            source: 'queue',
            itemType: 'track',
            url: vid ? ('https://music.youtube.com/watch?v=' + vid) : '',
            videoId: vid
          });
        }
        if (out.length > 0) return out;
      }
    } catch (e) {}

    // 2. Fallback: DOM queue items
    const items = [];
    const queueEls = document.querySelectorAll('ytmusic-player-queue-item');
    if (queueEls.length > 0) {
      queueEls.forEach((el, idx) => {
        const title = txt(el.querySelector('.song-title'));
        if (!title) return;
        const artist = txt(el.querySelector('.byline'));
        const duration = txt(el.querySelector('.duration'));
        const img = el.querySelector('img');
        const selected = el.hasAttribute('selected') || (el.hasAttribute('play-button-state') && el.getAttribute('play-button-state') === 'playing');
        let vid = '';
        try {
          const d = el.data || (el.__data && el.__data.data) || null;
          if (d) {
            vid = d.videoId || (d.navigationEndpoint && d.navigationEndpoint.watchEndpoint && d.navigationEndpoint.watchEndpoint.videoId) || '';
          }
        } catch (e) {}
        items.push({
          index: idx,
          title,
          artist,
          duration,
          thumbnailUrl: validImgSrc(img),
          isSelected: selected,
          source: 'queue',
          itemType: 'track',
          url: vid ? ('https://music.youtube.com/watch?v=' + vid) : '',
          videoId: vid
        });
      });
    }
    return items.slice(0, 80);
  }

  function extractGuidePlaylists() {
    const out = [];
    const seen = new Set();
    const entries = document.querySelectorAll('ytmusic-guide-renderer ytmusic-guide-entry-renderer');
    entries.forEach((entry) => {
      let id = '';
      let thumb = '';
      const a = entry.querySelector('a[href*="list="]');
      if (a) {
        const href = a.getAttribute('href') || '';
        const m = href.match(/[?&]list=([A-Za-z0-9_-]+)/);
        if (m) id = m[1];
      }
      if (!id) {
        const d = entry.data || (entry.__data && entry.__data.data) || null;
        const bid = d && d.navigationEndpoint && d.navigationEndpoint.browseEndpoint && d.navigationEndpoint.browseEndpoint.browseId;
        if (typeof bid === 'string' && bid.startsWith('VL') && bid.length > 2) {
          id = bid.slice(2);
        }
        if (d && d.thumbnail && d.thumbnail.thumbnails) {
          thumb = pickThumb(d.thumbnail.thumbnails);
        }
      }
      if (!id || id === 'SE') return;
      if (seen.has(id.toLowerCase())) return;
      seen.add(id.toLowerCase());
      const title = txt(entry.querySelector('.title, yt-formatted-string.title')) || txt(a);
      if (!title) return;
      const sub = txt(entry.querySelector('.subtitle, yt-formatted-string.subtitle')) || 'Плейлист YouTube Music';
      if (!thumb) thumb = validImgSrc(entry.querySelector('img'));
      out.push({
        id,
        title,
        subtitle: sub,
        url: 'https://music.youtube.com/playlist?list=' + id,
        thumbnailUrl: thumb,
        badge: id === 'LM' ? 'liked' : 'playlist'
      });
    });
    return out;
  }

  function parsePlaylistsFromBrowse(data) {
    const found = [];
    const seen = new Set();
    const pushPl = (id, title, subtitle, thumbnailUrl) => {
      if (!id || !title) return;
      if (id === 'SE') return;
      const key = id.toLowerCase();
      if (seen.has(key)) return;
      seen.add(key);
      found.push({
        id,
        title,
        subtitle: subtitle || 'Плейлист YouTube Music',
        url: 'https://music.youtube.com/playlist?list=' + id,
        thumbnailUrl: thumbnailUrl || '',
        badge: id === 'LM' ? 'liked' : 'playlist'
      });
    };

    walkObjects(data, (obj) => {
      const item = obj.musicTwoRowItemRenderer;
      if (item) {
        const title = runsText(item.title);
        if (!title) return;
        let id = '';
        const bid = item.navigationEndpoint && item.navigationEndpoint.browseEndpoint && item.navigationEndpoint.browseEndpoint.browseId;
        if (typeof bid === 'string' && bid.startsWith('VL') && bid.length > 2) {
          id = bid.slice(2);
        }
        if (!id) {
          const ov = item.thumbnailOverlay && item.thumbnailOverlay.musicItemThumbnailOverlayRenderer;
          const pbtn = ov && ov.content && ov.content.musicPlayButtonRenderer;
          const plId = pbtn && pbtn.playNavigationEndpoint && pbtn.playNavigationEndpoint.watchPlaylistEndpoint && pbtn.playNavigationEndpoint.watchPlaylistEndpoint.playlistId;
          if (typeof plId === 'string' && plId.length > 0) id = plId;
        }
        if (!id && item.navigationEndpoint && item.navigationEndpoint.watchPlaylistEndpoint) {
          id = item.navigationEndpoint.watchPlaylistEndpoint.playlistId || '';
        }
        if (!id) return;
        const subtitle = runsText(item.subtitle);
        const thumbs = item.thumbnailRenderer && item.thumbnailRenderer.musicThumbnailRenderer &&
                       item.thumbnailRenderer.musicThumbnailRenderer.thumbnail &&
                       item.thumbnailRenderer.musicThumbnailRenderer.thumbnail.thumbnails;
        pushPl(id, title, subtitle, pickThumb(thumbs));
        return;
      }

      const row = obj.musicResponsiveListItemRenderer;
      if (row && Array.isArray(row.flexColumns)) {
        const col0 = row.flexColumns[0] && row.flexColumns[0].musicResponsiveListItemFlexColumnRenderer &&
                     row.flexColumns[0].musicResponsiveListItemFlexColumnRenderer.text;
        const title = runsText(col0);
        if (!title) return;
        let id = '';
        const bid = row.navigationEndpoint && row.navigationEndpoint.browseEndpoint && row.navigationEndpoint.browseEndpoint.browseId;
        if (typeof bid === 'string' && bid.startsWith('VL') && bid.length > 2) {
          id = bid.slice(2);
        }
        if (!id) {
          const ov = row.overlay && row.overlay.musicItemThumbnailOverlayRenderer;
          const pbtn = ov && ov.content && ov.content.musicPlayButtonRenderer;
          const plId = pbtn && pbtn.playNavigationEndpoint && pbtn.playNavigationEndpoint.watchPlaylistEndpoint && pbtn.playNavigationEndpoint.watchPlaylistEndpoint.playlistId;
          if (typeof plId === 'string' && plId.length > 0) id = plId;
        }
        if (!id) return;
        const col1 = row.flexColumns[1] && row.flexColumns[1].musicResponsiveListItemFlexColumnRenderer &&
                     row.flexColumns[1].musicResponsiveListItemFlexColumnRenderer.text;
        const subtitle = runsText(col1);
        const thumbs = row.thumbnail && row.thumbnail.musicThumbnailRenderer &&
                       row.thumbnail.musicThumbnailRenderer.thumbnail &&
                       row.thumbnail.musicThumbnailRenderer.thumbnail.thumbnails;
        pushPl(id, title, subtitle, pickThumb(thumbs));
      }
    });
    return found;
  }

  async function fetchAccountPlaylists(force) {
    if (playlistFetchInFlight) return;
    const minInterval = cachedAccountPlaylists.length > 0 ? 20000 : 4000;
    if (!force && (Date.now() - lastPlaylistFetchMs) < minInterval) return;
    if (!parseSignedIn()) {
      cachedAccountPlaylists = [];
      return;
    }
    playlistFetchInFlight = true;
    try {
      let found = [];
      const data = await innertubePost('browse', { browseId: 'FEmusic_liked_playlists' });
      if (data) found = parsePlaylistsFromBrowse(data);
      if (found.length === 0) {
        const lib = await innertubePost('browse', { browseId: 'FEmusic_library_landing' });
        if (lib) found = parsePlaylistsFromBrowse(lib);
      }
      lastPlaylistFetchMs = Date.now();
      if (found.length > 0) {
        cachedAccountPlaylists = found.slice(0, 60);
        collectSnapshot(true);
      }
    } catch (e) {
    } finally {
      playlistFetchInFlight = false;
    }
  }

  function getMergedAccountPlaylists() {
    const out = [];
    const seen = new Set();
    const pushAll = (arr) => {
      for (const p of arr) {
        if (!p || !p.id) continue;
        const key = p.id.toLowerCase();
        if (seen.has(key)) continue;
        seen.add(key);
        out.push(p);
      }
    };
    pushAll(cachedAccountPlaylists);
    pushAll(extractGuidePlaylists());
    return out.slice(0, 60);
  }

  function parseSearchResponse(data) {
)JS";

inline constexpr const char* kYtmBridgeScriptPart2 = R"JS(
    const tracks = [];
    const others = [];
    const seen = new Set();

    const addItem = (item) => {
      if (!item || !item.title || !item.url) return;
      const key = item.url.toLowerCase();
      if (seen.has(key)) return;
      seen.add(key);
      if (item.itemType === 'track') tracks.push(item);
      else others.push(item);
    };

    // 1. Top Result card (musicCardShelfRenderer)
    walkObjects(data, (obj) => {
      const card = obj.musicCardShelfRenderer;
      if (!card) return;
      const title = runsText(card.title);
      if (!title) return;
      const subParts = (card.subtitle && Array.isArray(card.subtitle.runs))
        ? card.subtitle.runs.map(r => (r.text || '').trim()).filter(s => s && s !== '•' && s !== '·')
        : [];
      let duration = '';
      const artistParts = [];
      for (const s of subParts) {
        if (/^\d{1,2}:\d{2}(:\d{2})?$/.test(s)) duration = s;
        else artistParts.push(s);
      }
      const artist = artistParts.join(' · ');
      const thumbs = card.thumbnail && card.thumbnail.musicThumbnailRenderer &&
                     card.thumbnail.musicThumbnailRenderer.thumbnail &&
                     card.thumbnail.musicThumbnailRenderer.thumbnail.thumbnails;
      const thumbnailUrl = pickThumb(thumbs);

      let videoId = '';
      let playlistId = '';
      let browseId = '';
      const ep = card.onTap || (card.title && card.title.runs && card.title.runs[0] && card.title.runs[0].navigationEndpoint);
      if (ep) {
        if (ep.watchEndpoint && ep.watchEndpoint.videoId) videoId = ep.watchEndpoint.videoId;
        if (ep.watchPlaylistEndpoint && ep.watchPlaylistEndpoint.playlistId) playlistId = ep.watchPlaylistEndpoint.playlistId;
        if (ep.browseEndpoint && ep.browseEndpoint.browseId) browseId = ep.browseEndpoint.browseId;
      }
      if (!videoId && !playlistId && Array.isArray(card.buttons)) {
        for (const b of card.buttons) {
          const bep = (b && b.buttonRenderer && (b.buttonRenderer.command || b.buttonRenderer.navigationEndpoint)) || null;
          if (bep && bep.watchEndpoint && bep.watchEndpoint.videoId) { videoId = bep.watchEndpoint.videoId; break; }
          if (bep && bep.watchPlaylistEndpoint && bep.watchPlaylistEndpoint.playlistId) { playlistId = bep.watchPlaylistEndpoint.playlistId; break; }
        }
      }
      if (!playlistId && browseId && browseId.startsWith('VL')) playlistId = browseId.slice(2);

      let url = '';
      let itemType = 'track';
      if (videoId) {
        url = 'https://music.youtube.com/watch?v=' + videoId;
        itemType = 'track';
      } else if (playlistId) {
        url = 'https://music.youtube.com/playlist?list=' + playlistId;
        itemType = 'playlist';
      } else if (browseId && !browseId.startsWith('UC')) {
        url = 'https://music.youtube.com/browse/' + browseId;
        itemType = 'playlist';
      }

      if (url) {
        addItem({ title, artist, duration, thumbnailUrl, isSelected: false, source: 'search', itemType, url });
      }
    });

    // 2. All list rows (musicResponsiveListItemRenderer) across Songs / Videos / Albums / Playlists
    walkObjects(data, (obj) => {
      const row = obj.musicResponsiveListItemRenderer;
      if (!row || !Array.isArray(row.flexColumns)) return;

      const col0 = row.flexColumns[0] && row.flexColumns[0].musicResponsiveListItemFlexColumnRenderer &&
                   row.flexColumns[0].musicResponsiveListItemFlexColumnRenderer.text;
      const title = runsText(col0);
      if (!title) return;

      const col1 = row.flexColumns[1] && row.flexColumns[1].musicResponsiveListItemFlexColumnRenderer &&
                   row.flexColumns[1].musicResponsiveListItemFlexColumnRenderer.text;
      const subParts = (col1 && Array.isArray(col1.runs))
        ? col1.runs.map(r => (r.text || '').trim()).filter(s => s && s !== '•' && s !== '·')
        : [];
      let duration = '';
      const artistParts = [];
      for (const s of subParts) {
        if (/^\d{1,2}:\d{2}(:\d{2})?$/.test(s)) duration = s;
        else artistParts.push(s);
      }
      const artist = artistParts.join(' · ');

      const thumbs = row.thumbnail && row.thumbnail.musicThumbnailRenderer &&
                     row.thumbnail.musicThumbnailRenderer.thumbnail &&
                     row.thumbnail.musicThumbnailRenderer.thumbnail.thumbnails;
      const thumbnailUrl = pickThumb(thumbs);

      let videoId = (row.playlistItemData && row.playlistItemData.videoId) || '';
      let playlistId = '';
      let browseId = '';

      if (!videoId && col0 && Array.isArray(col0.runs)) {
        for (const r of col0.runs) {
          const ep = r && r.navigationEndpoint;
          if (ep && ep.watchEndpoint && ep.watchEndpoint.videoId) { videoId = ep.watchEndpoint.videoId; break; }
          if (ep && ep.watchPlaylistEndpoint && ep.watchPlaylistEndpoint.playlistId) playlistId = ep.watchPlaylistEndpoint.playlistId;
          if (ep && ep.browseEndpoint && ep.browseEndpoint.browseId) browseId = ep.browseEndpoint.browseId;
        }
      }
      if (!videoId && row.navigationEndpoint && row.navigationEndpoint.watchEndpoint && row.navigationEndpoint.watchEndpoint.videoId) {
        videoId = row.navigationEndpoint.watchEndpoint.videoId;
      }
      if (!videoId) {
        const ov = row.overlay && row.overlay.musicItemThumbnailOverlayRenderer;
        const pbtn = ov && ov.content && ov.content.musicPlayButtonRenderer;
        const ep = pbtn && pbtn.playNavigationEndpoint;
        if (ep && ep.watchEndpoint && ep.watchEndpoint.videoId) videoId = ep.watchEndpoint.videoId;
        if (ep && ep.watchPlaylistEndpoint && ep.watchPlaylistEndpoint.playlistId) playlistId = ep.watchPlaylistEndpoint.playlistId;
      }
      if (!browseId && row.navigationEndpoint && row.navigationEndpoint.browseEndpoint) {
        browseId = row.navigationEndpoint.browseEndpoint.browseId || '';
      }
      if (!playlistId && browseId && browseId.startsWith('VL')) playlistId = browseId.slice(2);

      let url = '';
      let itemType = 'track';
      if (videoId) {
        url = 'https://music.youtube.com/watch?v=' + videoId;
        itemType = 'track';
      } else if (playlistId) {
        url = 'https://music.youtube.com/playlist?list=' + playlistId;
        itemType = 'playlist';
      } else if (browseId && !browseId.startsWith('UC')) {
        url = 'https://music.youtube.com/browse/' + browseId;
        itemType = 'playlist';
      }

      if (url) {
        addItem({ title, artist, duration, thumbnailUrl, isSelected: false, source: 'search', itemType, url, videoId });
      }
    });

    const out = tracks.concat(others).slice(0, 40);
    for (let i = 0; i < out.length; i++) out[i].index = i;
    return out;
  }

  function parsePlaylistTracksFromBrowse(data) {
    const out = [];
    const seen = new Set();
    walkObjects(data, (obj) => {
      const row = obj.musicResponsiveListItemRenderer;
      if (!row || !Array.isArray(row.flexColumns)) return;

      const col0 = row.flexColumns[0] && row.flexColumns[0].musicResponsiveListItemFlexColumnRenderer &&
                   row.flexColumns[0].musicResponsiveListItemFlexColumnRenderer.text;
      const title = runsText(col0);
      if (!title) return;

      let videoId = (row.playlistItemData && row.playlistItemData.videoId) || '';
      if (!videoId && col0 && Array.isArray(col0.runs)) {
        for (const r of col0.runs) {
          const ep = r && r.navigationEndpoint;
          if (ep && ep.watchEndpoint && ep.watchEndpoint.videoId) { videoId = ep.watchEndpoint.videoId; break; }
        }
      }
      if (!videoId && row.overlay && row.overlay.musicItemThumbnailOverlayRenderer) {
        const pbtn = row.overlay.musicItemThumbnailOverlayRenderer.content &&
                     row.overlay.musicItemThumbnailOverlayRenderer.content.musicPlayButtonRenderer;
        const ep = pbtn && pbtn.playNavigationEndpoint;
        if (ep && ep.watchEndpoint && ep.watchEndpoint.videoId) videoId = ep.watchEndpoint.videoId;
      }
      if (!videoId) return;
      if (seen.has(videoId)) return;
      seen.add(videoId);

      const col1 = row.flexColumns[1] && row.flexColumns[1].musicResponsiveListItemFlexColumnRenderer &&
                   row.flexColumns[1].musicResponsiveListItemFlexColumnRenderer.text;
      const artist = runsText(col1);

      let duration = '';
      if (Array.isArray(row.fixedColumns) && row.fixedColumns.length > 0) {
        const fc0 = row.fixedColumns[0] && row.fixedColumns[0].musicResponsiveListItemFixedColumnRenderer &&
                    row.fixedColumns[0].musicResponsiveListItemFixedColumnRenderer.text;
        duration = runsText(fc0);
      }

      const thumbs = row.thumbnail && row.thumbnail.musicThumbnailRenderer &&
                     row.thumbnail.musicThumbnailRenderer.thumbnail &&
                     row.thumbnail.musicThumbnailRenderer.thumbnail.thumbnails;
      const thumbnailUrl = pickThumb(thumbs);

      out.push({
        index: out.length,
        title,
        artist,
        duration,
        thumbnailUrl,
        isSelected: false,
        source: 'playlist',
        itemType: 'track',
        url: 'https://music.youtube.com/watch?v=' + videoId,
        videoId
      });
    });
    return out.slice(0, 120);
  }

  function dispatchYtServiceEndpoint(target, endpoint) {
    const t = target || document.querySelector('ytmusic-player-page') || document.querySelector('ytmusic-app');
    if (!t || !endpoint) return false;
    try {
      const ev = new CustomEvent('yt-action', {
        bubbles: true,
        composed: true,
        detail: {
          actionName: 'yt-service-request',
          args: [t, endpoint],
          optionalAction: false,
          returnValue: []
        }
      });
      t.dispatchEvent(ev);
      if (ev.detail && Array.isArray(ev.detail.returnValue) && ev.detail.returnValue.length > 0) {
        return true;
      }
    } catch (e) {}
    try {
      const app = document.querySelector('ytmusic-app');
      if (app && typeof app.fire === 'function') {
        app.fire('yt-service-request', [t, endpoint]);
        return true;
      }
    } catch (e) {}
    return true;
  }

  function postQueueFeedback(ok, action, message) {
    if (window.chrome && window.chrome.webview) {
      window.chrome.webview.postMessage(JSON.stringify({
        type: 'queueAction',
        ok: !!ok,
        action: action || '',
        message: message || ''
      }));
    }
  }
)JS";

inline constexpr const char* kYtmBridgeScriptPart3 = R"JS(
  function extractSearchResultsDom() {
    if (!location.pathname.startsWith('/search')) return [];
    const out = [];
    const seen = new Set();
    const rows = document.querySelectorAll('ytmusic-card-shelf-renderer, ytmusic-shelf-renderer ytmusic-responsive-list-item-renderer');
    rows.forEach((row) => {
      const titleEl = row.querySelector('.title-column yt-formatted-string, .title a, .title yt-formatted-string, yt-formatted-string.title, .title');
      const title = txt(titleEl);
      if (!title) return;
      const sec = Array.from(row.querySelectorAll('.secondary-flex-columns yt-formatted-string, .subtitle yt-formatted-string'))
        .map(e => txt(e)).filter(s => s && s !== '•' && s !== '·');
      let duration = '';
      const artistParts = [];
      for (const s of sec) {
        if (/^\d{1,2}:\d{2}(:\d{2})?$/.test(s)) duration = s;
        else artistParts.push(s);
      }
      const artist = artistParts.join(' · ');
      const linkEl = row.querySelector('a[href*="watch?v="], a[href*="playlist?list="], a[href*="browse/"]');
      const href = linkEl ? (linkEl.getAttribute('href') || '') : '';
      const isPlaylist = href.includes('playlist?list=') || href.includes('browse/');
      const url = href ? (href.startsWith('http') ? href : ('https://music.youtube.com/' + href.replace(/^\/+/, ''))) : '';
      const thumb = validImgSrc(row.querySelector('ytmusic-thumbnail-renderer img, img'));
      const key = (url || (title + '|' + artist)).toLowerCase();
      if (seen.has(key)) return;
      seen.add(key);
      out.push({
        index: out.length,
        title,
        artist,
        duration,
        thumbnailUrl: thumb,
        isSelected: false,
        source: 'search',
        itemType: isPlaylist ? 'playlist' : 'track',
        url
      });
    });
    return out.slice(0, 40);
  }

  let unavailableFallbackVid = '';

  function isMainYoutubeHost() {
    return location.hostname === 'www.youtube.com' || location.hostname === 'm.youtube.com' || location.hostname === 'youtube.com';
  }

  function checkUnavailableMusicVideoFallback() {
    if (isMainYoutubeHost() || !location.pathname.startsWith('/watch')) return;
    const urlObj = new URL(location.href);
    const vid = urlObj.searchParams.get('v') || '';
    if (!vid || vid === unavailableFallbackVid) return;
    const errEl = document.querySelector('yt-player-error-message-renderer, .ytp-error-content-wrap, ytmusic-player-error-message-renderer');
    const errText = txt(errEl).toLowerCase();
    const hasErr = errEl && errEl.offsetParent !== null &&
      (errText.includes('unavailable') || errText.includes('недоступно') || errText.includes('not available') || errText.includes('недоступен'));
    if (hasErr) {
      unavailableFallbackVid = vid;
      postQueueFeedback(true, 'fallback', 'Открыто через YouTube');
      location.href = 'https://www.youtube.com/watch?v=' + encodeURIComponent(vid);
    }
  }

  function collectSnapshot(forceLists) {
    const v = getVideo();
    const isYtMain = isMainYoutubeHost();
    const bar = isYtMain ? null : getPlayerBar();
    const signedIn = parseSignedIn();

    if (!isYtMain && signedIn && !wasSignedIn) {
      wasSignedIn = true;
      setTimeout(() => fetchAccountPlaylists(true), 600);
    } else if (!isYtMain && !signedIn) {
      wasSignedIn = false;
    }

    const urlObj = new URL(location.href);
    const playlistId = urlObj.searchParams.get('list') || '';
    const videoId = urlObj.searchParams.get('v') || '';

    let title = 'YouTube Music';
    let artist = '';
    let album = '';
    let artworkUrl = '';

    if (isYtMain) {
      title = txt(document.querySelector('ytd-watch-metadata h1 yt-formatted-string, h1.ytd-watch-metadata, #title h1')) ||
              (document.title || '').replace(/\s*-\s*YouTube\s*$/i, '').trim() || 'YouTube';
      artist = txt(document.querySelector('ytd-watch-metadata ytd-channel-name #text, #owner ytd-channel-name a')) || 'YouTube';
      album = 'YouTube Видео';
      if (videoId) artworkUrl = 'https://i.ytimg.com/vi/' + videoId + '/hqdefault.jpg';
    } else {
      title = txt(bar ? bar.querySelector('.title.ytmusic-player-bar') : null) || 'YouTube Music';
      if (bar) {
        const byline = bar.querySelector('.byline.ytmusic-player-bar');
        if (byline) {
          const parts = txt(byline).split('•').map(s => s.trim()).filter(Boolean);
          artist = parts[0] || '';
          if (parts.length > 1 && !/^\d{4}$/.test(parts[1])) album = parts[1];
        }
      }
      if (!artist && title === 'YouTube Music') {
        artist = 'Выберите плейлист или войдите в аккаунт';
      }
      const imgEl = bar ? bar.querySelector('img.image.ytmusic-player-bar, .thumbnail-image-wrapper img') : null;
      artworkUrl = validImgSrc(imgEl);
      if (!artworkUrl && videoId) artworkUrl = 'https://i.ytimg.com/vi/' + videoId + '/hqdefault.jpg';
    }

    const isPlaying = v ? (!v.paused && !v.ended && v.readyState > 1) : false;
    const currentTime = v && isFinite(v.currentTime) ? v.currentTime : 0;
    const duration = v && isFinite(v.duration) ? v.duration : 0;
    const volume = v ? Math.round((v.volume || 0) * 100) : 80;
    const isMuted = v ? !!v.muted : false;

    const snap = {
      type: 'state',
      isLoaded: true,
      isSignedIn: signedIn,
      title,
      artist,
      album,
      artworkUrl,
      isPlaying,
      currentTime,
      duration,
      volume,
      isMuted,
      likeStatus: parseLikeStatus(bar),
      repeatMode: parseRepeatMode(bar),
      isShuffled: parseShuffle(bar),
      currentUrl: location.href,
      playlistId,
      videoId
    };

    if (forceLists && !isYtMain) {
      snap.queue = extractQueue();
      snap.playlists = getMergedAccountPlaylists();
      if (location.pathname.startsWith('/search')) {
        snap.searchResults = extractSearchResultsDom();
      }
      snap.hasLists = true;
    }

    const json = JSON.stringify(snap);
    if (json !== lastSnapshotJson || forceLists) {
      lastSnapshotJson = json;
      if (window.chrome && window.chrome.webview) {
        window.chrome.webview.postMessage(json);
      }
    }
  }

  function tryAutoPlayOnPage() {
    if (!pendingAutoPlay) return;
    if (location.pathname.startsWith('/watch')) {
      const v = getVideo();
      if (v && v.readyState >= 2) {
        pendingAutoPlay = false;
        pendingShuffle = false;
        if (v.paused) v.play().catch(() => {});
      }
      return;
    }

    const shuffleBtn = document.querySelector(
      'ytmusic-responsive-header-renderer button[aria-label*="Перемешать"], ' +
      'ytmusic-responsive-header-renderer button[aria-label*="Shuffle"], ' +
      'ytmusic-editable-playlist-detail-header-renderer button[aria-label*="Перемешать"], ' +
      'ytmusic-editable-playlist-detail-header-renderer button[aria-label*="Shuffle"], ' +
      'ytmusic-detail-header-renderer [aria-label*="Перемешать"], ' +
      'ytmusic-detail-header-renderer [aria-label*="Shuffle"]'
    );
    const playBtn = document.querySelector(
      'ytmusic-responsive-header-renderer ytmusic-play-button-renderer, ' +
      'ytmusic-editable-playlist-detail-header-renderer ytmusic-play-button-renderer, ' +
      'ytmusic-detail-header-renderer ytmusic-play-button-renderer, ' +
      'ytmusic-responsive-header-renderer button[aria-label*="Воспроизвести"], ' +
      'ytmusic-responsive-header-renderer button[aria-label*="Play"], ' +
      'ytmusic-detail-header-renderer [aria-label*="Воспроизвести"], ' +
      'ytmusic-detail-header-renderer [aria-label*="Play"], ' +
      'ytmusic-playlist-shelf-renderer ytmusic-responsive-list-item-renderer ytmusic-play-button-renderer'
    );
    if (pendingShuffle && shuffleBtn) {
      pendingAutoPlay = false;
      pendingShuffle = false;
      shuffleBtn.click();
      return;
    }
    if (playBtn) {
      pendingAutoPlay = false;
      pendingShuffle = false;
      playBtn.click();
      return;
    }
    const v = getVideo();
    if (v && v.readyState >= 2) {
      pendingAutoPlay = false;
      pendingShuffle = false;
      if (v.paused) v.play().catch(() => {});
    }
  }
)JS";

inline constexpr const char* kYtmBridgeScriptPart4 = R"JS(
  async function fetchQueueDatas(body) {
    try {
      const app = document.querySelector('ytmusic-app');
      if (app && app.networkManager && typeof app.networkManager.fetch === 'function') {
        const res = await app.networkManager.fetch('/music/get_queue', body);
        if (res && Array.isArray(res.queueDatas)) return res.queueDatas;
      }
    } catch (e) {}
    try {
      const res = await innertubePost('music/get_queue', body);
      if (res && Array.isArray(res.queueDatas)) return res.queueDatas;
    } catch (e) {}
    return [];
  }

  function extractQueueItemsFromDatas(queueDatas) {
    if (!Array.isArray(queueDatas)) return [];
    const out = [];
    for (const it of queueDatas) {
      if (!it || typeof it !== 'object') continue;
      const content = it.content || null;
      if (!content) continue;
      // Skip explicit error / unplayable renderers
      if (content.playlistPanelVideoRenderer && content.playlistPanelVideoRenderer.unplayableText) continue;
      out.push(content);
    }
    return out;
  }

  function insertItemsIntoReduxQueue(items, insertPos) {
    const { q, store } = getQueueController();
    if (!q || !store || typeof q.dispatch !== 'function' || !Array.isArray(items) || items.length === 0) {
      return -1;
    }
    const state = store.getState();
    const qState = state && state.queue ? state.queue : {};
    const curItems = Array.isArray(qState.items) ? qState.items : [];
    let insertIdx = curItems.length;
    if (insertPos === 'INSERT_AFTER_CURRENT_VIDEO') {
      const selIdx = curItems.findIndex((it) => {
        const r = it && (
          it.playlistPanelVideoRenderer ||
          (it.playlistPanelVideoWrapperRenderer &&
           it.playlistPanelVideoWrapperRenderer.primaryRenderer &&
           it.playlistPanelVideoWrapperRenderer.primaryRenderer.playlistPanelVideoRenderer)
        );
        return !!(r && r.selected);
      });
      insertIdx = selIdx >= 0 ? (selIdx + 1) : curItems.length;
    }
    q.dispatch({
      type: 'ADD_ITEMS',
      payload: {
        nextQueueItemId: qState.nextQueueItemId,
        index: insertIdx,
        items,
        shuffleEnabled: false,
        shouldAssignIds: true
      }
    });
    return insertIdx;
  }

  window.__overgridYtm = {
    togglePlayPause() {
      const btn = document.querySelector('ytmusic-player-bar #play-pause-button, ytmusic-player-bar .play-pause-button, .ytp-play-button');
      if (btn) { btn.click(); return; }
      const v = getVideo();
      if (v) { if (v.paused) v.play().catch(() => {}); else v.pause(); }
    },
    next() {
      const btn = document.querySelector('ytmusic-player-bar .next-button, a.ytp-next-button');
      if (btn) btn.click();
    },
    prev() {
      const btn = document.querySelector('ytmusic-player-bar .previous-button, a.ytp-prev-button');
      if (btn) btn.click();
    },
    seek(sec) {
      const v = getVideo();
      if (v && isFinite(v.duration) && v.duration > 0) {
        v.currentTime = Math.max(0, Math.min(sec, Math.max(0, v.duration - 0.5)));
      }
      setTimeout(() => collectSnapshot(false), 80);
    },
    setVolume(vol) {
      const v = getVideo();
      const clamped = Math.max(0, Math.min(100, vol));
      if (v) {
        v.volume = clamped / 100.0;
        if (clamped > 0 && v.muted) v.muted = false;
      }
      const slider = document.querySelector('ytmusic-player-bar #volume-slider');
      if (slider) {
        slider.value = clamped;
        slider.dispatchEvent(new Event('change', { bubbles: true }));
      }
    },
    toggleMute() {
      const btn = document.querySelector('ytmusic-player-bar .volume, .ytp-mute-button');
      if (btn) { btn.click(); return; }
      const v = getVideo();
      if (v) v.muted = !v.muted;
    },
    toggleLike() {
      const btn = document.querySelector('ytmusic-player-bar ytmusic-like-button-renderer yt-button-shape.like button, ytmusic-player-bar ytmusic-like-button-renderer #button-shape-like button, ytmusic-player-bar ytmusic-like-button-renderer .like');
      if (btn) btn.click();
    },
    toggleDislike() {
      const btn = document.querySelector('ytmusic-player-bar ytmusic-like-button-renderer yt-button-shape.dislike button, ytmusic-player-bar ytmusic-like-button-renderer #button-shape-dislike button, ytmusic-player-bar ytmusic-like-button-renderer .dislike');
      if (btn) btn.click();
    },
    toggleShuffle() {
      const btn = document.querySelector('ytmusic-player-bar .shuffle');
      if (btn) btn.click();
    },
    cycleRepeat() {
      const btn = document.querySelector('ytmusic-player-bar .repeat');
      if (btn) btn.click();
    },
    playQueueIndex(idx) {
      const { q } = getQueueController();
      if (q && typeof q.dispatch === 'function') {
        q.dispatch({ type: 'SET_INDEX', payload: idx });
        setTimeout(() => collectSnapshot(true), 220);
        return;
      }
      const items = document.querySelectorAll('ytmusic-player-queue-item');
      if (items[idx]) {
        const playBtn = items[idx].querySelector('ytmusic-play-button-renderer, .left-items');
        if (playBtn) playBtn.click();
        else items[idx].click();
      }
    },
    async playVideo(videoId, playlistId) {
      if (!videoId) return;
      unavailableFallbackVid = '';
      if (!isMainYoutubeHost() && !playlistId) {
        const { q, store } = getQueueController();
        if (q && store && typeof q.dispatch === 'function') {
          try {
            const qState = store.getState().queue || {};
            const datas = await fetchQueueDatas({
              queueContextParams: qState.queueContextParams || '',
              queueInsertPosition: 'INSERT_AFTER_CURRENT_VIDEO',
              videoIds: [videoId]
            });
            const items = extractQueueItemsFromDatas(datas);
            if (items.length > 0) {
              const targetIdx = insertItemsIntoReduxQueue(items, 'INSERT_AFTER_CURRENT_VIDEO');
              if (targetIdx >= 0) {
                q.dispatch({ type: 'SET_INDEX', payload: targetIdx });
                setTimeout(() => {
                  const v = getVideo();
                  if (v && v.paused) v.play().catch(() => {});
                  collectSnapshot(true);
                }, 350);
                return;
              }
            } else {
              // Video not indexed in YouTube Music catalog -> play directly on YouTube!
              postQueueFeedback(true, 'fallback', 'Воспроизведение видео с YouTube');
              location.href = 'https://www.youtube.com/watch?v=' + encodeURIComponent(videoId);
              return;
            }
          } catch (e) {}
        }
      }
      const url = 'https://music.youtube.com/watch?v=' + encodeURIComponent(videoId) +
                  (playlistId ? ('&list=' + encodeURIComponent(playlistId)) : '');
      this.armAutoPlay(false);
      location.href = url;
    },
    async addVideoToQueue(videoId, playNext) {
      if (!videoId) return;
      if (isMainYoutubeHost()) {
        location.href = 'https://music.youtube.com/watch?v=' + encodeURIComponent(videoId);
        return;
      }
      const { q, store } = getQueueController();
      const qItems = (store && store.getState().queue && store.getState().queue.items) || [];
      if (!q || !store || qItems.length === 0) {
        await this.playVideo(videoId, '');
        return;
      }
      const pos = playNext ? 'INSERT_AFTER_CURRENT_VIDEO' : 'INSERT_AT_END';
      const datas = await fetchQueueDatas({
        queueContextParams: (store.getState().queue && store.getState().queue.queueContextParams) || '',
        queueInsertPosition: pos,
        videoIds: [videoId]
      });
      const items = extractQueueItemsFromDatas(datas);
      if (items.length > 0) {
        const idx = insertItemsIntoReduxQueue(items, pos);
        if (idx >= 0) {
          postQueueFeedback(true, 'add', playNext ? 'Добавлено следующим в очередь' : 'Добавлено в очередь');
          setTimeout(() => collectSnapshot(true), 180);
          return;
        }
      }
      postQueueFeedback(false, 'add', 'Видео недоступно в очереди YT Music (нажмите «Включить сейчас»)');
    },
    async addPlaylistToQueue(playlistId, playNext) {
      if (!playlistId) return;
      const cleanId = playlistId.startsWith('VL') ? playlistId.slice(2) : playlistId;
      if (isMainYoutubeHost()) {
        location.href = 'https://music.youtube.com/playlist?list=' + encodeURIComponent(cleanId);
        return;
      }
      const { q, store } = getQueueController();
      const qItems = (store && store.getState().queue && store.getState().queue.items) || [];
      if (!q || !store || qItems.length === 0) {
        location.href = 'https://music.youtube.com/playlist?list=' + encodeURIComponent(cleanId);
        this.armAutoPlay(false);
        postQueueFeedback(true, 'play', 'Запуск плейлиста');
        return;
      }
      const pos = playNext ? 'INSERT_AFTER_CURRENT_VIDEO' : 'INSERT_AT_END';
      const datas = await fetchQueueDatas({
        queueContextParams: (store.getState().queue && store.getState().queue.queueContextParams) || '',
        queueInsertPosition: pos,
        playlistId: cleanId
      });
      const items = extractQueueItemsFromDatas(datas);
      if (items.length > 0) {
        const idx = insertItemsIntoReduxQueue(items, pos);
        if (idx >= 0) {
          postQueueFeedback(true, 'add', 'Плейлист добавлен в очередь (' + items.length + ')');
          setTimeout(() => collectSnapshot(true), 220);
          return;
        }
      }
      postQueueFeedback(false, 'add', 'Не удалось добавить плейлист в очередь');
    },
    removeQueueIndex(idx) {
      const { q, store } = getQueueController();
      if (q && typeof q.dispatch === 'function') {
        q.dispatch({ type: 'REMOVE_ITEM', payload: idx });
        postQueueFeedback(true, 'remove', 'Удалено из очереди');
        setTimeout(() => collectSnapshot(true), 120);
        return;
      }
      if (store && typeof store.dispatch === 'function') {
        store.dispatch({ type: 'REMOVE_ITEM', payload: idx });
        postQueueFeedback(true, 'remove', 'Удалено из очереди');
        setTimeout(() => collectSnapshot(true), 120);
        return;
      }
      postQueueFeedback(false, 'remove', 'Очередь ещё не инициализирована');
    },
    async fetchPlaylistTracks(playlistId, title) {
      if (!playlistId) return;
      const browseId = playlistId.startsWith('VL') ? playlistId : ('VL' + playlistId);
      try {
        const data = await innertubePost('browse', { browseId });
        const tracks = data ? parsePlaylistTracksFromBrowse(data) : [];
        if (window.chrome && window.chrome.webview) {
          window.chrome.webview.postMessage(JSON.stringify({
            type: 'playlistTracks',
            playlistId,
            title: title || '',
            tracks
          }));
        }
      } catch (e) {
        if (window.chrome && window.chrome.webview) {
          window.chrome.webview.postMessage(JSON.stringify({
            type: 'playlistTracks',
            playlistId,
            title: title || '',
            tracks: []
          }));
        }
      }
    },
    playSearchIndex(idx) {
      const rows = document.querySelectorAll('ytmusic-card-shelf-renderer, ytmusic-shelf-renderer ytmusic-responsive-list-item-renderer');
      if (rows[idx]) {
        const playBtn = rows[idx].querySelector('ytmusic-play-button-renderer');
        if (playBtn) { playBtn.click(); return; }
        const a = rows[idx].querySelector('a[href]');
        if (a) a.click();
      }
    },
    async searchAndQueue(query, playNow) {
      try {
        const data = await innertubePost('search', { query });
        if (data) {
          const results = parseSearchResponse(data);
          const firstTrack = results.find(r => r.itemType === 'track' && r.videoId);
          if (firstTrack && firstTrack.videoId) {
            if (playNow) {
              await this.playVideo(firstTrack.videoId, '');
              postQueueFeedback(true, 'play', 'Запуск: ' + firstTrack.title);
            } else {
              await this.addVideoToQueue(firstTrack.videoId, false);
              postQueueFeedback(true, 'add', 'В очередь: ' + firstTrack.title);
            }
            return;
          }
          const firstPl = results.find(r => r.itemType === 'playlist' && r.url);
          if (firstPl) {
            const m = firstPl.url.match(/[?&]list=([A-Za-z0-9_-]+)/);
            if (m) {
              if (playNow) {
                location.href = firstPl.url;
                this.armAutoPlay(false);
              } else {
                await this.addPlaylistToQueue(m[1], false);
              }
              return;
            }
          }
        }
      } catch (e) {}
      postQueueFeedback(false, 'add', 'Трек не найден: ' + query);
    },
    async search(query) {
      try {
        const data = await innertubePost('search', { query });
        if (data) {
          const results = parseSearchResponse(data);
          if (results.length > 0) {
            if (window.chrome && window.chrome.webview) {
              window.chrome.webview.postMessage(JSON.stringify({
                type: 'searchResults',
                query,
                results
              }));
            }
            return;
          }
        }
      } catch (e) {}
      // Fallback: navigate silently (beforeunload is already neutralized)
      try {
        location.href = 'https://music.youtube.com/search?q=' + encodeURIComponent(query);
      } catch (e) {
        if (window.chrome && window.chrome.webview) {
          window.chrome.webview.postMessage(JSON.stringify({ type: 'searchResults', query, results: [] }));
        }
      }
    },
    armAutoPlay(shuffle) {
      pendingAutoPlay = true;
      pendingShuffle = !!shuffle;
      let tries = 0;
      if (autoPlayTimer) clearInterval(autoPlayTimer);
      autoPlayTimer = setInterval(() => {
        tries++;
        tryAutoPlayOnPage();
        if (!pendingAutoPlay || tries > 40) {
          clearInterval(autoPlayTimer);
          autoPlayTimer = null;
        }
      }, 400);
    },
    refreshLists() {
      fetchAccountPlaylists(true);
      collectSnapshot(true);
    }
  };

  let tickCount = 0;
  setInterval(() => {
    tickCount++;
    const forceLists = (tickCount % 6 === 1);
    collectSnapshot(forceLists);
    if (tickCount % 4 === 0) checkUnavailableMusicVideoFallback();
    if (tickCount % 10 === 2) fetchAccountPlaylists(false);
    if (pendingAutoPlay) tryAutoPlayOnPage();
  }, 500);

  setTimeout(() => {
    fetchAccountPlaylists(true);
    collectSnapshot(true);
  }, 1100);
})();
)JS";

inline std::string get_ytm_bridge_script() {
  return std::string(kYtmBridgeScriptPart1) + kYtmBridgeScriptPart1b + kYtmBridgeScriptPart2 + kYtmBridgeScriptPart3 + kYtmBridgeScriptPart4;
}

} // namespace ytm
