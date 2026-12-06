/*
 * Open Sound Meter web remote.
 * The computer does the measuring; this page draws what it sends (server-sent
 * events, ten a second) and sends taps back (POST /cmd). Plain ES2015 so it runs
 * on older iPads.
 */
(function () {
  "use strict";

  var pin = "";
  try { pin = localStorage.getItem("osm-pin") || ""; } catch (e) { /* private mode */ }
  var stream = null;
  var last = null;              // the latest state from the computer
  var selectedId = null;        // measurement the Capture button stores
  var chartViews = {};          // slot -> {el, canvas, kind, ...}
  var spectrogramState = {};    // slot -> history canvas, smoothing, auto range
  var tapped = {};              // slot -> x fraction of a tap on the chart (readout)
  var sideSignature = "";

  function $(id) { return document.getElementById(id); }

  // ------------------------------------------------------------ connection
  function cmd(name, args) {
    return fetch("/cmd", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ pin: pin, cmd: name, args: args || {} })
    }).then(function (r) {
      if (r.status === 401) { showLogin("Wrong PIN: the computer may have a new one."); throw new Error("pin"); }
      if (r.status === 429) { showLogin("Too many tries: wait a minute."); throw new Error("busy"); }
      return r.json();
    }).then(function (j) {
      if (j && j.ok === false && j.error) { toast(j.error); }
      return j;
    }).catch(function (e) {
      if (e && e.message !== "pin" && e.message !== "busy") { toast("Not sent: no connection"); }
    });
  }

  function showLogin(message) {
    if (stream) { stream.close(); stream = null; }
    $("login").classList.remove("hidden");
    $("login-error").textContent = message || "";
    $("pin").value = pin;
  }

  function connect() {
    var entered = $("pin").value.replace(/\D/g, "");
    if (entered.length !== 4) { $("login-error").textContent = "The PIN has 4 digits."; return; }
    pin = entered;
    $("login-error").textContent = "Checking…";
    fetch("/cmd", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ pin: pin, cmd: "hello", args: {} })
    }).then(function (r) {
      if (r.status === 401) { $("login-error").textContent = "Wrong PIN."; return; }
      if (r.status === 429) { $("login-error").textContent = "Too many tries: wait a minute."; return; }
      try { localStorage.setItem("osm-pin", pin); } catch (e) { /* private mode */ }
      $("login").classList.add("hidden");
      openStream();
    }).catch(function () {
      $("login-error").textContent = "Can't reach the computer. Same Wi-Fi? Web remote on?";
    });
  }

  function openStream() {
    if (stream) { stream.close(); }
    stream = new EventSource("/events?pin=" + encodeURIComponent(pin));
    stream.onopen = function () { setStatus(true); };
    stream.onerror = function () { setStatus(false); };
    stream.onmessage = function (e) {
      try { last = JSON.parse(e.data); } catch (err) { return; }
      setStatus(true);
      render();
    };
  }

  var lastMessage = 0;
  function setStatus(ok) {
    if (ok) { lastMessage = Date.now(); }
    var el = $("status");
    el.classList.toggle("ok", ok);
    $("status-text").textContent = ok ? "live" : "reconnecting…";
  }
  setInterval(function () {
    if (stream && Date.now() - lastMessage > 3000) { setStatus(false); }
  }, 1000);

  var toastTimer = null;
  function toast(text) {
    var el = $("toast");
    el.textContent = text;
    el.classList.remove("hidden");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(function () { el.classList.add("hidden"); }, 2500);
  }

  // ------------------------------------------------------------ helpers
  function fmt(v, digits) {
    if (v === null || v === undefined || isNaN(v)) { return "—"; }
    return Number(v).toFixed(digits === undefined ? 1 : digits);
  }
  function esc(s) {
    return String(s === undefined || s === null ? "" : s)
      .replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
  }
  function freqLabel(f) {
    if (f >= 1000) { return (f / 1000) + "k"; }
    return String(f);
  }
  function duration(s) {
    s = Math.floor(s || 0);
    var h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60;
    s = s % 60;
    return h + ":" + (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s;
  }

  // ------------------------------------------------------------ render
  function render() {
    if (!last) { return; }
    renderViews();
    renderSide();
    renderCharts();
  }

  var viewSignature = "";
  function renderViews() {
    var sig = JSON.stringify(last.views) + last.view;
    if (sig === viewSignature) { return; }
    viewSignature = sig;
    var html = "";
    (last.views || []).forEach(function (v) {
      html += '<button data-view="' + esc(v.id) + '" class="' + (v.id === last.view ? "current" : "") + '">' +
              esc(v.name) + "</button>";
    });
    $("views").innerHTML = html;
  }

  function measurementList() {
    return (last.sources || []).filter(function (s) { return s.kind === "Measurement"; });
  }

  function captureTarget() {
    var list = measurementList();
    var chosen = null;
    list.forEach(function (m) { if (m.id === selectedId) { chosen = m; } });
    if (!chosen) {
      list.forEach(function (m) { if (!chosen && m.active && !m.hidden) { chosen = m; } });
    }
    return chosen;
  }

  function renderSide() {
    // generator
    var g = last.generator || {};
    var genButton = $("gen-toggle");
    genButton.textContent = g.enabled ? "On" : "Off";
    genButton.classList.toggle("on", !!g.enabled);
    $("gen-gain").textContent = fmt(g.gain) + " dB";
    $("gen-type").textContent = g.types && g.types[g.type] !== undefined ? g.types[g.type] : "";

    // capture / spatial
    var target = captureTarget();
    $("capture-target").textContent = target ? target.name : "no measurement on";
    var sp = last.spatial || {};
    $("spatial-off").classList.toggle("hidden", !!sp.active);
    $("spatial-on").classList.toggle("hidden", !sp.active);
    $("spatial-capture").textContent = "Capture position " + ((sp.count || 0) + 1);

    // SPL log
    var log = last.log || {};
    var logButton = $("log-toggle");
    logButton.textContent = log.running ? "Stop log" : "Start log";
    logButton.classList.toggle("on", !!log.running);
    logButton.classList.toggle("green", !log.running);
    $("log-label").textContent = log.label ? log.label + (log.source ? " · " + log.source : "") : "";
    if (log.running || log.hasData) {
      var w = (log.windows || {})[String(log.limitWindow || 15)] || {};
      $("log-now").innerHTML = "now <b>" + fmt(log.level) + "</b> · L" + esc(log.curve) + "eq " +
        (log.limitWindow || 15) + " min <b>" + fmt(w.now) + "</b><br>max peak " + fmt(log.maxPeak) +
        " · " + duration(log.elapsed);
    } else {
      $("log-now").textContent = "Set the weighting on the computer, then start.";
    }

    // lists: rebuild when their make-up changes, otherwise update in place
    var sources = last.sources || [];
    var sig = sources.map(function (s) { return s.id + s.name + s.kind + s.group + s.color; }).join("|");
    if (sig !== sideSignature) {
      sideSignature = sig;
      buildLists(sources);
    }
    sources.forEach(function (s) { updateSource(s); });
  }

  function buildLists(sources) {
    var mHtml = "", tHtml = "", lastGroup = null;
    sources.forEach(function (s) {
      if (s.kind === "Measurement") {
        mHtml += '<div class="measurement" id="m-' + s.id + '" data-select="' + s.id + '" style="border-color:' + s.color + '">' +
          '<div class="m-head"><span class="m-name">' + esc(s.name) + '</span>' +
          '<button data-active="' + s.id + '">on</button></div>' +
          '<div class="m-level"><div></div></div>' +
          '<div class="m-row"><span class="delay">– ms</span>' +
          '<button data-find="' + s.id + '">Find</button>' +
          '<button data-track="' + s.id + '">Track</button></div>' +
          '<div class="m-chirp"></div></div>';
      } else if (s.kind !== "Group") {
        if (s.group !== lastGroup) {
          lastGroup = s.group;
          if (s.group) { tHtml += '<div class="group-head">' + esc(s.group) + "</div>"; }
        }
        tHtml += '<div class="trace" id="t-' + s.id + '" data-toggle="' + s.id + '">' +
          '<span class="sw" style="background:' + s.color + '"></span><span class="nm">' + esc(s.name) + "</span></div>";
      }
    });
    $("measurements").innerHTML = mHtml || '<div class="dim">No measurements</div>';
    $("traces").innerHTML = tHtml || '<div class="dim">No captures yet</div>';
  }

  function updateSource(s) {
    if (s.kind === "Measurement") {
      var el = $("m-" + s.id);
      if (!el) { return; }
      el.classList.toggle("off", !s.active);
      el.classList.toggle("selected", captureTarget() && captureTarget().id === s.id);
      var active = el.querySelector("[data-active]");
      active.textContent = s.active ? "on" : "off";
      active.classList.toggle("green", s.active);
      // level: -60..0 dBFS
      var level = s.level === null || s.level === undefined ? -100 : s.level;
      var bar = el.querySelector(".m-level div");
      var pct = Math.max(0, Math.min(100, (level + 60) / 60 * 100));
      bar.style.width = pct + "%";
      bar.style.background = level > -3 ? "#e53935" : (level > -12 ? "#f0a000" : "#4caf50");
      el.querySelector(".delay").textContent = fmt(s.delay, 2) + " ms" +
        (Math.abs((s.estimated || 0) - (s.delay || 0)) > 0.05 && !s.track ? "  (est. " + fmt(s.estimated, 2) + ")" : "");
      var track = el.querySelector("[data-track]");
      track.classList.toggle("green", s.track && s.trackState === 2);
      track.classList.toggle("amber", s.track && s.trackState !== 2);
      el.querySelector(".m-chirp").textContent = s.chirp || "";
    } else if (s.kind !== "Group") {
      var t = $("t-" + s.id);
      if (t) { t.classList.toggle("off", !s.active); }
    }
  }

  // ------------------------------------------------------------ charts
  function renderCharts() {
    var charts = last.charts || [];
    var host = $("charts");
    var slots = charts.map(function (c) { return c.slot + ":" + c.type; }).join(",");
    if (host.getAttribute("data-slots") !== slots) {
      host.setAttribute("data-slots", slots);
      host.innerHTML = "";
      chartViews = {};
      charts.forEach(function (c) {
        var el = document.createElement("div");
        el.className = "chart";
        el.setAttribute("data-slot", c.slot);
        host.appendChild(el);
        chartViews[c.slot] = { el: el, type: c.type };
        buildChart(chartViews[c.slot], c);
      });
      if (!charts.length) {
        host.innerHTML = '<div class="chart"><div class="note">No charts in this view</div></div>';
      }
    }
    charts.forEach(function (c) {
      var view = chartViews[c.slot];
      if (view) { drawChart(view, c); }
    });
  }

  var drawnTypes = { Spectrum: 1, Spectrogram: 1, Magnitude: 1, Phase: 1, Coherence: 1, Impulse: 1 };

  function buildChart(view, c) {
    if (drawnTypes[c.type]) {
      view.canvas = document.createElement("canvas");
      view.el.appendChild(view.canvas);
      var label = document.createElement("div");
      label.className = "label";
      label.textContent = c.type;
      view.el.appendChild(label);
      view.canvas.addEventListener("click", function (e) {
        var r = view.canvas.getBoundingClientRect();
        var fx = (e.clientX - r.left) / r.width;
        if (tapped[c.slot] !== undefined && Math.abs(tapped[c.slot] - fx) < 0.02) {
          delete tapped[c.slot];
        } else {
          tapped[c.slot] = fx;
        }
      });
    } else if (c.type === "Numeric") {
      view.box = document.createElement("div");
      view.box.className = "meters";
      view.el.appendChild(view.box);
    } else if (c.type === "Clock") {
      view.box = document.createElement("div");
      view.box.className = "clock";
      view.el.appendChild(view.box);
    } else if (c.type === "SPL Log") {
      view.box = document.createElement("div");
      view.box.className = "logpanel";
      view.el.appendChild(view.box);
    } else {
      view.el.innerHTML = '<div class="note">' + esc(c.type) + " is shown on the computer</div>";
    }
  }

  function sizeCanvas(canvas) {
    var ratio = window.devicePixelRatio || 1;
    var w = canvas.clientWidth, h = canvas.clientHeight;
    if (canvas.width !== Math.round(w * ratio) || canvas.height !== Math.round(h * ratio)) {
      canvas.width = Math.round(w * ratio);
      canvas.height = Math.round(h * ratio);
    }
    var ctx = canvas.getContext("2d");
    ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
    return { ctx: ctx, w: w, h: h };
  }

  function drawChart(view, c) {
    if (c.type === "Numeric") { return drawMeters(view, c); }
    if (c.type === "Clock") { return drawClock(view); }
    if (c.type === "SPL Log") { return drawLogPanel(view); }
    if (!view.canvas) { return; }
    var s = sizeCanvas(view.canvas);
    if (s.w < 10 || s.h < 10) { return; }
    if (c.type === "Spectrogram") { return drawSpectrogram(view, c, s); }
    drawXY(view, c, s);
  }

  // log frequency axis or linear time axis, grid, traces
  function axes(c, s) {
    var left = 40, bottom = 18, top = 6, right = 6;
    var plot = { x: left, y: top, w: s.w - left - right, h: s.h - top - bottom };
    var logX = c.type !== "Impulse";
    var xmin = c.xmin, xmax = c.xmax;
    plot.xOf = logX ? function (f) { return plot.x + plot.w * Math.log(f / xmin) / Math.log(xmax / xmin); }
                    : function (t) { return plot.x + plot.w * (t - xmin) / (xmax - xmin); };
    plot.vOfX = logX ? function (px) { return xmin * Math.pow(xmax / xmin, (px - plot.x) / plot.w); }
                     : function (px) { return xmin + (xmax - xmin) * (px - plot.x) / plot.w; };
    plot.yOf = function (v) { return plot.y + plot.h * (c.ymax - v) / (c.ymax - c.ymin); };
    plot.logX = logX;
    return plot;
  }

  function niceStep(range, target) {
    var raw = range / target;
    var p = Math.pow(10, Math.floor(Math.log10(raw)));
    var n = raw / p;
    return (n < 1.5 ? 1 : n < 3 ? 2 : n < 7 ? 5 : 10) * p;
  }

  function drawGrid(ctx, c, plot, s) {
    ctx.fillStyle = "#000";
    ctx.fillRect(0, 0, s.w, s.h);
    ctx.strokeStyle = "#26262a";
    ctx.lineWidth = 1;
    ctx.fillStyle = "#8a8a8f";
    ctx.font = "11px -apple-system, Roboto, sans-serif";
    ctx.textAlign = "center";
    ctx.textBaseline = "top";
    var xs;
    if (plot.logX) {
      xs = [31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000];
    } else {
      xs = [];
      var st = niceStep(c.xmax - c.xmin, 8);
      for (var t = Math.ceil(c.xmin / st) * st; t <= c.xmax; t += st) { xs.push(Math.round(t * 1000) / 1000); }
    }
    xs.forEach(function (v) {
      if (v < c.xmin || v > c.xmax) { return; }
      var x = Math.round(plot.xOf(v)) + 0.5;
      ctx.beginPath(); ctx.moveTo(x, plot.y); ctx.lineTo(x, plot.y + plot.h); ctx.stroke();
      ctx.fillText(plot.logX ? freqLabel(v) : v + "", x, plot.y + plot.h + 3);
    });
    var ys = niceStep(c.ymax - c.ymin, Math.max(3, Math.floor(plot.h / 40)));
    if (c.type === "Phase") { ys = 45; }
    ctx.textAlign = "right";
    ctx.textBaseline = "middle";
    for (var v = Math.ceil(c.ymin / ys) * ys; v <= c.ymax + 1e-6; v += ys) {
      var y = Math.round(plot.yOf(v)) + 0.5;
      ctx.beginPath(); ctx.moveTo(plot.x, y); ctx.lineTo(plot.x + plot.w, y); ctx.stroke();
      ctx.fillText(Math.round(v * 100) / 100 + "", plot.x - 4, y);
    }
  }

  function hexToRgba(hex, a) {
    var n = parseInt(hex.slice(1), 16);
    return "rgba(" + ((n >> 16) & 255) + "," + ((n >> 8) & 255) + "," + (n & 255) + "," + a + ")";
  }

  function drawXY(view, c, s) {
    var ctx = s.ctx;
    var plot = axes(c, s);
    drawGrid(ctx, c, plot, s);
    ctx.save();
    ctx.beginPath();
    ctx.rect(plot.x, plot.y, plot.w, plot.h);
    ctx.clip();
    ctx.lineJoin = "round";
    (c.series || []).forEach(function (series) {
      var x = series.x, y = series.y;
      if (!x || !x.length) { return; }
      var bottomY = plot.y + plot.h;
      if (c.type === "Spectrum" && c.mode === 1) {
        // bars
        ctx.fillStyle = hexToRgba(series.color, 0.75);
        for (var b = 0; b < x.length; ++b) {
          if (y[b] === null) { continue; }
          var x0 = b > 0 ? (plot.xOf(x[b - 1]) + plot.xOf(x[b])) / 2 : plot.xOf(x[b]) - 2;
          var x1 = b + 1 < x.length ? (plot.xOf(x[b]) + plot.xOf(x[b + 1])) / 2 : plot.xOf(x[b]) + 2;
          var yy = plot.yOf(y[b]);
          ctx.fillRect(x0 + 0.5, yy, Math.max(1, x1 - x0 - 1), bottomY - yy);
        }
        return;
      }
      ctx.beginPath();
      var open = false, firstX = 0, lastX = 0, prev = null;
      for (var i = 0; i < x.length; ++i) {
        if (y[i] === null) { open = false; prev = null; continue; }
        var px = plot.xOf(x[i]), py = plot.yOf(y[i]);
        // phase wraps: don't draw the jump
        if (c.type === "Phase" && prev !== null && Math.abs(y[i] - prev) > 180) { open = false; }
        if (!open) { ctx.moveTo(px, py); open = true; if (!i) { firstX = px; } } else { ctx.lineTo(px, py); }
        lastX = px;
        prev = y[i];
      }
      if (c.type === "Spectrum" && c.fill) {
        ctx.save();
        ctx.lineTo(lastX, bottomY);
        ctx.lineTo(plot.xOf(x[0]), bottomY);
        ctx.closePath();
        ctx.fillStyle = hexToRgba(series.color, 0.45);
        ctx.fill();
        ctx.restore();
        // the outline again, on top of the fill
        ctx.beginPath();
        for (var k = 0; k < x.length; ++k) {
          if (y[k] === null) { continue; }
          if (!k) { ctx.moveTo(plot.xOf(x[k]), plot.yOf(y[k])); } else { ctx.lineTo(plot.xOf(x[k]), plot.yOf(y[k])); }
        }
      }
      ctx.strokeStyle = series.color;
      ctx.lineWidth = 1.6;
      ctx.stroke();
    });
    ctx.restore();
    drawReadout(ctx, c, plot);
  }

  // tap a chart: a line with each trace's value there
  function drawReadout(ctx, c, plot) {
    var fx = tapped[c.slot];
    if (fx === undefined) { return; }
    var px = fx * (plot.x + plot.w + 6);
    if (px < plot.x || px > plot.x + plot.w) { return; }
    var v = plot.vOfX(px);
    ctx.strokeStyle = "rgba(255,255,255,0.7)";
    ctx.setLineDash([4, 4]);
    ctx.beginPath(); ctx.moveTo(px + 0.5, plot.y); ctx.lineTo(px + 0.5, plot.y + plot.h); ctx.stroke();
    ctx.setLineDash([]);
    var lines = [plot.logX ? (v >= 1000 ? (v / 1000).toFixed(2) + " kHz" : v.toFixed(v < 100 ? 1 : 0) + " Hz")
                           : v.toFixed(2) + " ms"];
    var colors = ["#fff"];
    (c.series || []).forEach(function (series) {
      var best = -1, dist = 1e9;
      for (var i = 0; i < series.x.length; ++i) {
        var d = Math.abs((plot.logX ? Math.log(series.x[i]) - Math.log(v) : series.x[i] - v));
        if (d < dist && series.y[i] !== null) { dist = d; best = i; }
      }
      if (best >= 0) { lines.push(fmt(series.y[best]) + (c.type === "Phase" ? "°" : "")); colors.push(series.color); }
    });
    ctx.font = "bold 13px -apple-system, Roboto, sans-serif";
    ctx.textBaseline = "top";
    var right = px > plot.x + plot.w - 90;
    ctx.textAlign = right ? "right" : "left";
    var tx = right ? px - 6 : px + 6;
    for (var j = 0; j < lines.length; ++j) {
      ctx.fillStyle = "rgba(0,0,0,0.65)";
      var tw = ctx.measureText(lines[j]).width;
      ctx.fillRect(right ? tx - tw - 3 : tx - 3, plot.y + 4 + j * 17, tw + 6, 16);
      ctx.fillStyle = colors[j];
      ctx.fillText(lines[j], tx, plot.y + 5 + j * 17);
    }
  }

  // ------------------------------------------------------------ spectrograph
  function heat(p) {
    var stops = [[0, [5, 8, 82]], [0.5, [13, 46, 199]], [1, [13, 153, 26]], [1.35, [209, 184, 10]],
                 [1.65, [230, 36, 10]], [2, [255, 255, 255]]];
    return interpolate(stops, p);
  }
  function classic(p) {
    return interpolate([[0, [33, 150, 243]], [1, [139, 195, 74]], [2, [244, 67, 54]]], p);
  }
  function interpolate(stops, p) {
    if (p <= stops[0][0]) { return stops[0][1]; }
    for (var i = 1; i < stops.length; ++i) {
      if (p <= stops[i][0]) {
        var a = stops[i - 1], b = stops[i];
        var t = (p - a[0]) / (b[0] - a[0]);
        return [a[1][0] + (b[1][0] - a[1][0]) * t, a[1][1] + (b[1][1] - a[1][1]) * t, a[1][2] + (b[1][2] - a[1][2]) * t];
      }
    }
    return stops[stops.length - 1][1];
  }

  function drawSpectrogram(view, c, s) {
    var ctx = s.ctx;
    var plot = axes(c, s);
    var st = spectrogramState[c.slot];
    var pw = Math.max(1, Math.round(plot.w)), ph = Math.max(1, Math.round(plot.h));
    if (!st || st.w !== pw || st.h !== ph) {
      st = spectrogramState[c.slot] = {
        w: pw, h: ph, history: document.createElement("canvas"), smooth: null,
        peak: -1000, lastTime: last.time
      };
      st.history.width = pw;
      st.history.height = ph;
    }
    var series = (c.series || [])[0];
    var now = last.time;
    var dt = Math.max(0.01, (now - st.lastTime) / 1000);
    st.lastTime = now;
    if (series && series.x.length) {
      // light smoothing over time, in power, as the computer does
      var tau = (c.smoothing || 0) / 1000;
      var k = tau > 0 ? 1 - Math.exp(-dt / tau) : 1;
      if (!st.smooth || st.smooth.length !== series.y.length) { st.smooth = series.y.map(function () { return 0; }); k = 1; }
      var levels = [], rowPeak = -1000;
      for (var i = 0; i < series.y.length; ++i) {
        var power = series.y[i] === null ? 0 : Math.pow(10, series.y[i] / 10);
        st.smooth[i] += k * (power - st.smooth[i]);
        var db = st.smooth[i] > 0 ? 10 * Math.log10(st.smooth[i]) : -140;
        levels.push(db);
        if (db > rowPeak) { rowPeak = db; }
      }
      // auto range: follow the peak (fast up, slow down)
      if (rowPeak < -130) { rowPeak = -130; }
      if (rowPeak > st.peak) {
        st.peak = Math.min(rowPeak, Math.max(st.peak + 15 * dt, rowPeak - 12));
      } else {
        st.peak = Math.max(rowPeak, st.peak - 4 * dt);
      }
      var min = c.min, mid = c.mid, max = c.max;
      if (c.auto) {
        var top = Math.max(st.peak, -80);
        max = top + 12; mid = top - 6; min = top - (c.span || 50);
      }
      // one new row at the bottom; the rest moves up
      var rows = 40; // about 4 s, as on the computer
      var rowH = Math.max(1, Math.round(ph / rows));
      var h = st.history.getContext("2d");
      h.drawImage(st.history, 0, -rowH);
      var img = h.createImageData(pw, 1);
      var j = 0, floor = -140;
      for (var x = 0; x < pw; ++x) {
        var f = plot.vOfX(plot.x + x + 0.5);
        while (j + 1 < series.x.length && series.x[j + 1] < f) { j++; }
        var v;
        if (f <= series.x[0]) { v = levels[0]; }
        else if (j + 1 >= series.x.length) { v = levels[levels.length - 1]; }
        else {
          var t = Math.log(f / series.x[j]) / Math.log(series.x[j + 1] / series.x[j]);
          v = levels[j] + (levels[j + 1] - levels[j]) * t;
        }
        var p = v < mid ? (v - min) / (mid - min) : 1 + (v - mid) / (max - mid);
        var fade = (c.scheme === 1 ? (min - floor) : 10) / (mid - min);
        var alpha = p < 0 ? Math.max(0, Math.min(1, 1 + p / fade)) : 1;
        var rgb = c.scheme === 1 ? classic(Math.max(0, Math.min(2, p))) : heat(Math.max(0, Math.min(2, p)));
        var o = x * 4;
        img.data[o] = rgb[0] * alpha; img.data[o + 1] = rgb[1] * alpha; img.data[o + 2] = rgb[2] * alpha; img.data[o + 3] = 255;
      }
      for (var r = 0; r < rowH; ++r) { h.putImageData(img, 0, ph - rowH + r); }
    }
    // frame: axes over a black background, history inside
    ctx.fillStyle = "#000";
    ctx.fillRect(0, 0, s.w, s.h);
    ctx.drawImage(st.history, plot.x, plot.y, plot.w, plot.h);
    ctx.strokeStyle = "rgba(255,255,255,0.12)";
    ctx.fillStyle = "#8a8a8f";
    ctx.font = "11px -apple-system, Roboto, sans-serif";
    ctx.textAlign = "center";
    ctx.textBaseline = "top";
    [31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000].forEach(function (fq) {
      if (fq < c.xmin || fq > c.xmax) { return; }
      var gx = Math.round(plot.xOf(fq)) + 0.5;
      ctx.beginPath(); ctx.moveTo(gx, plot.y); ctx.lineTo(gx, plot.y + plot.h); ctx.stroke();
      ctx.fillText(freqLabel(fq), gx, plot.y + plot.h + 3);
    });
  }

  // ------------------------------------------------------------ meters, clock, log
  function drawMeters(view, c) {
    var meters = c.meters || [];
    var rows = c.rows || 1, cols = c.columns || Math.max(1, meters.length);
    var sig = rows + "x" + cols + ":" + meters.length;
    if (view.sig !== sig) {
      view.sig = sig;
      view.box.style.gridTemplateColumns = "repeat(" + cols + ", 1fr)";
      view.box.style.gridTemplateRows = "repeat(" + rows + ", 1fr)";
      var html = "";
      meters.forEach(function () { html += '<div class="meter"><div class="t"></div><div class="v"></div><div class="s"></div></div>'; });
      view.box.innerHTML = html;
    }
    var cells = view.box.children;
    var height = view.el.clientHeight / rows, width = view.el.clientWidth / cols;
    var size = Math.max(16, Math.min(height * 0.45, width / 4.2));
    for (var i = 0; i < meters.length && i < cells.length; ++i) {
      var m = meters[i] || {};
      cells[i].children[0].textContent = m.title || "";
      var v = cells[i].children[1];
      v.textContent = m.value || "";
      v.style.fontSize = size + "px";
      v.classList.toggle("over", !!m.over);
      cells[i].children[2].textContent = m.source || "";
      cells[i].children[2].style.color = m.color || "#c8c8c8";
    }
  }

  function drawClock(view) {
    var d = new Date();
    function two(n) { return (n < 10 ? "0" : "") + n; }
    view.box.textContent = two(d.getHours()) + ":" + two(d.getMinutes()) + ":" + two(d.getSeconds());
    view.box.style.fontSize = Math.min(view.el.clientHeight * 0.6, view.el.clientWidth / 5) + "px";
  }

  function drawLogPanel(view) {
    var log = last.log || {};
    var w = log.windows || {};
    if (!view.tiles) {
      // built once and updated in place, so the button stays put under a finger
      var html = "";
      for (var i = 0; i < 7; ++i) {
        html += '<div class="tile"><div class="n"></div><div class="val"></div><div class="x"></div></div>';
      }
      html += '<div class="tile"><button class="big" data-log="1" style="width:90%"></button></div>';
      view.box.innerHTML = html;
      view.tiles = view.box.children;
    }
    var c = log.curve || "A";
    var items = [
      [(log.label || "L") + " now", log.level, "", false],
      ["L" + (log.peakCurve || "C") + "peak max", log.maxPeak, "", false],
      [(log.label || "") + " max", log.maxLevel, "", false],
      ["L" + c + "eq whole log", log.leqTotal, log.running || log.hasData ? duration(log.elapsed) : "", false]
    ];
    [5, 10, 15].forEach(function (m) {
      var x = w[String(m)] || {};
      var over = log.limit > 0 && log.limitWindow === m && x.max !== null && x.max !== undefined && x.max > log.limit;
      items.push(["L" + c + "eq " + m + " min max", x.max, log.hasData ? (x.partial ? "so far · " : "") + "now " + fmt(x.now) : "", over]);
    });
    for (var k = 0; k < items.length; ++k) {
      var tile = view.tiles[k];
      tile.children[0].textContent = items[k][0];
      tile.children[1].textContent = fmt(items[k][1]);
      tile.children[2].textContent = items[k][2];
      tile.classList.toggle("over", items[k][3]);
    }
    var button = view.tiles[7].children[0];
    button.textContent = log.running ? "Stop log" : "Start log";
    button.classList.toggle("on", !!log.running);
    button.classList.toggle("green", !log.running);
  }

  // ------------------------------------------------------------ input
  document.addEventListener("click", function (e) {
    var t = e.target;
    while (t && t !== document && !t.getAttribute("data-view") && !t.getAttribute("data-active") &&
           !t.getAttribute("data-find") && !t.getAttribute("data-track") && !t.getAttribute("data-toggle") &&
           !t.getAttribute("data-select") && !t.getAttribute("data-gain") && !t.getAttribute("data-log") && !t.id) {
      t = t.parentNode;
    }
    if (!t || t === document || !last) { return; }
    var source = function (id) {
      var found = null;
      (last.sources || []).forEach(function (s) { if (s.id === id) { found = s; } });
      return found;
    };
    var a;
    if ((a = t.getAttribute("data-view"))) { cmd("view", { id: a }); return; }
    if ((a = t.getAttribute("data-active"))) { var s1 = source(a); if (s1) { cmd("active", { id: a, value: !s1.active }); } return; }
    if ((a = t.getAttribute("data-find"))) { cmd("find", { id: a }); return; }
    if ((a = t.getAttribute("data-track"))) { var s2 = source(a); if (s2) { cmd("track", { id: a, value: !s2.track }); } return; }
    if ((a = t.getAttribute("data-toggle"))) { var s3 = source(a); if (s3) { cmd("active", { id: a, value: !s3.active }); } return; }
    if ((a = t.getAttribute("data-gain"))) { cmd("generatorGain", { delta: Number(a) }); return; }
    if (t.getAttribute("data-log")) { cmd(last.log && last.log.running ? "logStop" : "logStart"); return; }
    if ((a = t.getAttribute("data-select"))) { selectedId = a; renderSide(); return; }
    switch (t.id) {
      case "connect": connect(); break;
      case "gen-toggle": cmd("generator", { enabled: !(last.generator && last.generator.enabled) }); break;
      case "capture":
      case "spatial-capture":
        var target = captureTarget();
        if (!target) { toast("No measurement is on"); break; }
        cmd("capture", { id: target.id }).then(function (j) { if (j && j.ok) { toast("Captured " + target.name); } });
        break;
      case "capture-all": cmd("captureAll"); toast("Captured all"); break;
      case "spatial-start": cmd("spatialStart"); break;
      case "spatial-stop": cmd("spatialStop"); break;
      case "reset-avg": cmd("resetAverages"); toast("Averages reset"); break;
      case "log-toggle": cmd(last.log && last.log.running ? "logStop" : "logStart"); break;
    }
  });
  $("connect").addEventListener("click", connect);
  $("pin").addEventListener("keydown", function (e) { if (e.key === "Enter") { connect(); } });

  // the clock ticks even between frames; redraw on rotate
  setInterval(function () {
    Object.keys(chartViews).forEach(function (slot) {
      if (chartViews[slot].type === "Clock") { drawClock(chartViews[slot]); }
    });
  }, 250);
  window.addEventListener("resize", function () { spectrogramState = {}; render(); });

  // start: with a saved PIN, go straight in
  if (pin.length === 4) {
    $("pin").value = pin;
    connect();
  } else {
    showLogin("");
  }
})();
