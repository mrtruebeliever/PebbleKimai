// PebbleKimai plugin: the running Kimai timer as a source (for complications on
// any watchface, and for Index), plus actions to stop it or restart the last
// entry. It runs in the Pebble app only when something reads from it or calls
// an action, and is started fresh each time: nothing is kept in variables.
//
// The server URL and API token are the ones the watchapp's settings page saved
// (localStorage is shared with the app's PebbleKit JS).

var CATEGORY = 'kimai';
var ITEM = 'timer';
var TTL_MS = 60 * 1000;  // elapsed time is shown in minutes

function getBase() {
  var u = (localStorage.getItem('KIMAI_URL') || '').trim();
  return u.replace(/\/+$/, '').replace(/\/api$/i, '');
}
function getToken() { return (localStorage.getItem('KIMAI_TOKEN') || '').trim(); }

// fetch is what the plugin docs name; resolves to the parsed JSON or rejects
// with an Error whose .code is a plugin error code.
function api(method, path) {
  if (!getBase() || !getToken()) {
    return Promise.reject(fail('AUTH_REQUIRED', 'Set the Kimai server and token in PebbleKimai\'s settings'));
  }
  return fetch(getBase() + path, {
    method: method,
    headers: { 'Authorization': 'Bearer ' + getToken() }
  }).then(function (res) {
    if (res.status === 401 || res.status === 403) throw fail('AUTH_REQUIRED', 'Kimai refused the API token');
    if (!res.ok) throw fail('UNKNOWN', 'Kimai answered ' + res.status);
    return res.text().then(function (t) { return t ? JSON.parse(t) : null; });
  }, function (e) {
    var denied = e && e.name === 'NotAllowedError';
    throw fail(denied ? 'PERMISSION_DENIED' : 'PLUGIN_UNAVAILABLE', String((e && e.message) || e));
  });
}

function fail(code, message) { var e = new Error(message); e.code = code; return e; }

function idOf(x) { return (x && typeof x === 'object') ? x.id : x; }
function nameOf(x) { return (x && typeof x === 'object' && x.name) ? String(x.name) : ''; }

function hm(sec) {
  var m = Math.max(0, Math.floor(sec / 60));
  var h = Math.floor(m / 60);
  m = m % 60;
  return h + ':' + (m < 10 ? '0' : '') + m;
}

// Local midnight as Kimai's plain datetime (read in the Kimai user's timezone).
function todayStart() {
  var d = new Date();
  function p(n) { return (n < 10 ? '0' : '') + n; }
  return d.getFullYear() + '-' + p(d.getMonth() + 1) + '-' + p(d.getDate()) + 'T00:00:00';
}

// shortText is promised to fit about 7 characters; the full name goes in longText.
// Kimai's stopwatch for watchfaces that show an icon beside a reading (Demi's
// tiles). A bitmap isn't recoloured by the watchface's theme, so it is drawn in
// orange, which reads on black and on white alike. '#' = ink, '.' = clear.
var ICON_MASK = [
  '....................',
  '.......######.......',
  '.......######.......',
  '.........##.........',
  '.........##...#.....',
  '.......######.##....',
  '.....##########.....',
  '....###......###....',
  '....##.......####...',
  '...##.......##.##...',
  '...##......##...##..',
  '...##.....##....##..',
  '...##.....##....##..',
  '...##...........##..',
  '....##.........##...',
  '....###.......###...',
  '.....####...####....',
  '.......#######......',
  '....................',
  '....................'
];
var ICON_PALETTE = [0x00, 0xF4];   // GColor8: clear, orange (0b11 11 01 00)

function base64(bytes) {
  var abc = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
  var out = '';
  for (var i = 0; i < bytes.length; i += 3) {
    var n = (bytes[i] << 16) | ((bytes[i + 1] || 0) << 8) | (bytes[i + 2] || 0);
    out += abc[(n >> 18) & 63] + abc[(n >> 12) & 63] +
           (i + 1 < bytes.length ? abc[(n >> 6) & 63] : '=') +
           (i + 2 < bytes.length ? abc[n & 63] : '=');
  }
  return out;
}

// The icon at the size asked for (nearest-neighbour from the 20 x 20 mask), as
// the plugin API's 4-bit palettised shape: rows of ceil(w / 2) bytes.
function iconShape(size) {
  var w = Math.max(1, Math.min(64, (size && size.w) || 20));
  var h = Math.max(1, Math.min(64, (size && size.h) || 20));
  var bytes = [];
  for (var y = 0; y < h; y++) {
    var row = ICON_MASK[Math.floor(y * 20 / h)];
    for (var x = 0; x < w; x += 2) {
      var a = row[Math.floor(x * 20 / w)] === '#' ? 1 : 0;
      var b = (x + 1 < w && row[Math.floor((x + 1) * 20 / w)] === '#') ? 1 : 0;
      bytes.push((a << 4) | b);
    }
  }
  return { icon: { pixels: base64(bytes), palette: base64(ICON_PALETTE), width: w, height: h } };
}

function text(t) {
  var short = t.length > 7 ? t.slice(0, 6).replace(/\s+$/, '') + '.' : t;
  return { shortText: { text: short }, longText: { text: t } };
}

function readTimer(request) {
  var wanted = request.properties;
  var needToday = !wanted || wanted.indexOf('today') !== -1;
  return Promise.all([
    api('GET', '/api/timesheets/active'),
    needToday ? api('GET', '/api/timesheets?begin=' + encodeURIComponent(todayStart()) + '&size=200')
              : Promise.resolve(null)
  ]).then(function (r) {
    var active = Array.isArray(r[0]) && r[0].length ? r[0][0] : null;
    var now = Date.now();
    var props = {};
    if (active) {
      var begin = new Date(active.begin).getTime();
      var elapsed = (now - begin) / 1000;
      props.running = { boolean: { value: true } };
      props.activity = text(nameOf(active.activity) || 'Kimai');
      props.project = text(nameOf(active.project));
      props.elapsed = { shortText: { text: hm(elapsed) },
                        numericValue: { value: Math.floor(elapsed / 60), unit: 'min' } };
      props.started = { timestamp: { value: Math.floor(begin / 1000) } };
    } else {
      props.running = { boolean: { value: false } };
      props.activity = text('Idle');
      props.project = text('');
      props.elapsed = { shortText: { text: '-' }, numericValue: { value: 0, unit: 'min' } };
    }
    if (Array.isArray(r[1])) {
      var total = 0;
      r[1].forEach(function (t) {
        if (typeof t.duration === 'number' && t.end) total += t.duration;
        else if (!t.end && t.begin) total += (now - new Date(t.begin).getTime()) / 1000;
      });
      props.today = { shortText: { text: hm(total) },
                      numericValue: { value: Math.floor(total / 60), unit: 'min' } };
    }
    // Bitmaps only when asked for, at the size asked (the plugin API's rule).
    if (request.iconPixelSize) props.icon = iconShape(request.iconPixelSize);
    return { validUntilMs: now + TTL_MS, instances: [{ instanceId: 'timer', properties: props }] };
  });
}

Pebble.registerSourceHandler(function (request, respond) {
  if (request.category !== CATEGORY || request.item !== ITEM) {
    respond.error('INVALID_REQUEST', 'Unknown source');
    return;
  }
  readTimer(request).then(function (data) { respond.data(data); }, function (e) {
    console.log('kimai plugin: ' + e.message);
    respond.error(e.code || 'UNKNOWN', e.message);
  });
});

// --- Actions -----------------------------------------------------------------

function stopAll() {
  return api('GET', '/api/timesheets/active').then(function (list) {
    list = Array.isArray(list) ? list : [];
    return list.reduce(function (p, t) {
      return p.then(function () { return api('PATCH', '/api/timesheets/' + t.id + '/stop'); });
    }, Promise.resolve()).then(function () { return list.length; });
  });
}

function postJson(path, body) {
  return fetch(getBase() + path, {
    method: 'POST',
    headers: { 'Authorization': 'Bearer ' + getToken(), 'Content-Type': 'application/json' },
    body: JSON.stringify(body)
  }).then(function (res) {
    if (!res.ok) throw fail('UNKNOWN', 'Kimai answered ' + res.status);
    return res.json();
  });
}

function restartLast() {
  return api('GET', '/api/timesheets?size=1&orderBy=begin&order=DESC').then(function (list) {
    var last = Array.isArray(list) && list[0];
    if (!last) throw fail('UNKNOWN', 'No earlier entry to restart');
    if (!last.end) return { already: true, last: last };
    return postJson('/api/timesheets', { project: idOf(last.project), activity: idOf(last.activity) })
      .then(function (ts) { return { already: false, last: ts }; });
  });
}

Pebble.registerActionHandler(function (request, respond) {
  var job;
  if (request.action === 'stop_timer') {
    job = stopAll().then(function (n) {
      return n ? 'Timer stopped' : 'No timer was running';
    });
  } else if (request.action === 'restart_last') {
    job = restartLast().then(function (r) {
      var name = nameOf(r.last.activity);
      return r.already ? 'Already running' + (name ? ': ' + name : '') : 'Started' + (name ? ': ' + name : '');
    });
  } else {
    respond.error('INVALID_ARGS', 'Unknown action');
    return;
  }
  job.then(function (t) {
    respond.ok({ text: t, refreshed: [CATEGORY + '/' + ITEM] });
  }, function (e) {
    console.log('kimai plugin action: ' + e.message);
    respond.error(e.code || 'UNKNOWN', e.message);
  });
});
