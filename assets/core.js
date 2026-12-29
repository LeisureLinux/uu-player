    /********** 全局变量与播放器 / 频道列表相关函数 **********
    /********** 原作者：Bocaletto Luca · 汉化与功能扩展：@LeisureLinux **********/
    let hls; // Hls.js 的全局实例
    const video = document.getElementById("videoPlayer");
    const spinner = document.getElementById("spinner");
    const channelsContainer = document.getElementById("channelsContainer");
    const channelListTitle = document.getElementById("channelListTitle");
    const historyItems = document.getElementById("historyItems");
    const urlInput = document.getElementById("m3uUrlInput");
    const uploadBtn = document.getElementById("uploadBtn");
    const channelSearch = document.getElementById("channelSearch");
    const filterSelect = document.getElementById("filterSelect");
    const probeBtn = document.getElementById("probeBtn");
    const stopProbeBtn = document.getElementById("stopProbeBtn");
    const clearHealthBtn = document.getElementById("clearHealthBtn");
    const autoPlayToggle = document.getElementById("autoPlayToggle");
    const quitBtn = document.getElementById("quitBtn");
    const probeStatus = document.getElementById("probeStatus");
    const tabLive = document.getElementById("tabLive");
    const tabVod = document.getElementById("tabVod");
    const vodPanel = document.getElementById("vodPanel");
    const vodSearchInput = document.getElementById("vodSearchInput");
    const vodSearchBtn = document.getElementById("vodSearchBtn");
    const vodClearBtn = document.getElementById("vodClearBtn");
    const vodStatus = document.getElementById("vodStatus");
    const vodResults = document.getElementById("vodResults");
    const vodDetail = document.getElementById("vodDetail");
    const vodRecent = document.getElementById("vodRecent");
    const themeSwitch = document.getElementById("themeSwitch");
    const fileInputBar = document.querySelector(".file-input");
    const THEME_KEY = "uuPlayerTheme";
    const THEMES = ["red", "orange", "purple", "white", "black"];
    
    let channels = []; // 已渲染的频道行元素数组
    let currentSelectedIndex = -1;
    const HISTORY_KEY = "uuPlayerHistory";
    const FAV_KEY = "uuPlayerFavorites";
    const CHANNELS_KEY = "uuPlayerChannels";
    const HEALTH_KEY = "uuPlayerHealth";
    const AUTOPLAY_KEY = "uuPlayerAutoPlayLast";
    const LAST_CH_KEY = "uuPlayerLastChannel";
    const HISTORY_MAX = 10;
    let playlistHistory = loadHistory();
    let favorites = loadFavorites();
    let allChannels = loadChannels();
    let health = loadHealth();
    let activeHistoryId = null;
    let probing = false;
    let probeMode = "checking"; // 探测模式："backend" | "browser" | "checking"
    const BROWSER_PROBE_TIMEOUT = 5000;
    let activeBrowserProbe = null;
    autoPlayToggle.checked = (function() {
      try { return localStorage.getItem(AUTOPLAY_KEY) === "1"; } catch (e) { return false; }
    })();
    autoPlayToggle.addEventListener("change", function() {
      try { localStorage.setItem(AUTOPLAY_KEY, autoPlayToggle.checked ? "1" : "0"); } catch (e) {}
    });

    // 渲染色系：默认黑色，记住上次选择
    function applyTheme(name) {
      const t = THEMES.indexOf(name) >= 0 ? name : "black";
      document.documentElement.setAttribute("data-theme", t);
      themeSwitch.querySelectorAll(".theme-dot").forEach(function(btn) {
        btn.classList.toggle("active", btn.dataset.theme === t);
      });
      try { localStorage.setItem(THEME_KEY, t); } catch (e) {}
    }
    (function initTheme() {
      let saved = "black";
      try { saved = localStorage.getItem(THEME_KEY) || "black"; } catch (e) {}
      applyTheme(saved);
      themeSwitch.querySelectorAll(".theme-dot").forEach(function(btn) {
        btn.addEventListener("click", function() { applyTheme(btn.dataset.theme); });
      });
    })();

    function saveLastChannel(url) {
      try { localStorage.setItem(LAST_CH_KEY, url); } catch (e) {}
    }

    function getLastChannel() {
      try { return localStorage.getItem(LAST_CH_KEY) || ""; } catch (e) { return ""; }
    }

    function healthRank(url) {
      const h = health[url];
      if (h === "ok") return 0;      // 可播：排最前
      if (h === "unknown") return 1; // 未确认
      if (!h) return 2;              // 未检测：不排前面
      return 3;                      // 失效 / 清单异常 / 分片不可用
    }

    function sortByHealthThenName(list) {
      return list.slice().sort(function(a, b) {
        const ra = healthRank(a.url), rb = healthRank(b.url);
        if (ra !== rb) return ra - rb;
        const na = String(a.name || ""), nb = String(b.name || "");
        try { return na.localeCompare(nb, "zh-CN"); } catch (e) { return na < nb ? -1 : (na > nb ? 1 : 0); }
      });
    }


    quitBtn.addEventListener("click", function() {
      if (isVodPlay) rememberVodProgress(video.currentSrc || video.src, video.currentTime, video.duration);
      if (hls) { try { hls.destroy(); } catch (e) {} hls = null; }
      probing = false;
      try { video.pause(); video.removeAttribute("src"); } catch (e) {}
      // 单二进制 exe：请求后台退出；网页版无 /api/quit，仅关闭标签
      fetch("/api/quit", { cache: "no-store" }).catch(function() {});
      setTimeout(function() { window.close(); }, 150);
    });

    async function detectProbeMode() {
      if (location.protocol === "file:") { probeMode = "backend"; return; }
      try {
        const resp = await fetch("/api/probe?url=", { cache: "no-store" });
        const ct = resp.headers.get("Content-Type") || "";
        const data = await resp.json();
        probeMode = (resp.ok && ct.indexOf("json") !== -1 && data && data.status === "bad_url")
          ? "backend" : "browser";
      } catch (e) {
        probeMode = "browser";
      }
    }
    detectProbeMode();

    function loadHealth() {
      try {
        const raw = localStorage.getItem(HEALTH_KEY);
        const parsed = raw ? JSON.parse(raw) : {};
        return (parsed && typeof parsed === "object") ? parsed : {};
      } catch (e) { return {}; }
    }

    function saveHealth() {
      try { localStorage.setItem(HEALTH_KEY, JSON.stringify(health)); } catch (e) {}
    }

    function healthLabel(s) {
      return ({ ok: "可播（已验证媒体流）", no_manifest: "清单异常",
                no_segment: "分片不可用", no_video: "非视频流",
                dead: "连接/HTTP 失败", unknown: "浏览器无法验证（CORS/超时，需在 exe 中检测）",
                bad_url: "无效地址" })[s] || "未检测";
    }

    async function probeOne(url) {
      if (probeMode === "backend") {
        const resp = await fetch("/api/probe?url=" + encodeURIComponent(url), { cache: "no-store" });
        return await resp.json();
      }
      return await probeInBrowser(url);
    }

    /* 浏览器原生探测：用独立 HLS.js 实例 + 隐藏 video 验证是否真有视频轨。
       受 CORS 限制无法验证的源标为 unknown（不误判为失效）。 */
    function probeInBrowser(url) {
      return new Promise(function(resolve) {
        let settled = false;
        let hls = null;
        const el = document.createElement("video");
        el.muted = true;
        el.playsInline = true;
        el.preload = "auto";
        function finish(status) {
          if (settled) return;
          settled = true;
          clearTimeout(timer);
          if (activeBrowserProbe === cancel) activeBrowserProbe = null;
          if (hls) { try { hls.destroy(); } catch (e) {} hls = null; }
          el.removeAttribute("src");
          try { el.load(); } catch (e) {}
          resolve({ status: status });
        }
        function cancel() { finish("unknown"); }
        activeBrowserProbe = cancel;
        const timer = setTimeout(function() { finish("unknown"); }, BROWSER_PROBE_TIMEOUT);
        el.addEventListener("loadedmetadata", function() {
          if (el.videoWidth > 0 || el.videoHeight > 0) finish("ok");
        });
        el.addEventListener("error", function() { finish("unknown"); });
        if (window.Hls && Hls.isSupported()) {
          hls = new Hls({ enableWorker: false, lowLatencyMode: false, maxBufferLength: 4 });
          hls.on(Hls.Events.MANIFEST_PARSED, function() {
            if (settled) return;
            finish("ok");
          });
          hls.on(Hls.Events.ERROR, function(event, data) {
            if (!settled && data && data.fatal) finish("unknown");
          });
          try { hls.loadSource(url); hls.attachMedia(el); }
          catch (e) { finish("unknown"); }
        } else {
          el.src = url;
          el.load();
        }
      });
    }

    async function runProbe() {
      if (probing) return;
      if (probeMode === "checking") await detectProbeMode();
      const targets = allChannels.filter(function(c) { return /^https?:\/\//i.test(c.url); });
      if (!targets.length) { probeStatus.textContent = "没有可检测的频道"; return; }
      probing = true;
      probeBtn.hidden = true;
      stopProbeBtn.hidden = false;
      let done = 0, okCount = 0, deadCount = 0, unknownCount = 0;
      const pending = targets.slice();
      const CONCURRENCY = probeMode === "backend" ? 4 : 2;
      const isWin7 = /Windows NT 6\.1/i.test(navigator.userAgent || "");
      const modeTag = probeMode === "backend"
        ? (isWin7 ? "WinHTTP 精确检测" : "本机精确检测")
        : "浏览器检测（受限）";
      probeStatus.textContent = modeTag + " 0/" + targets.length;

      async function worker() {
        while (probing && pending.length) {
          const ch = pending.shift();
          try {
            const res = await probeOne(ch.url);
            const st = res.status || "unknown";
            health[ch.url] = st;
            if (st === "ok") okCount++;
            else if (st === "unknown") unknownCount++;
            else deadCount++;
          } catch (e) {
            health[ch.url] = "unknown";
            unknownCount++;
          }
          done++;
          if (done % 3 === 0 || done === targets.length) {
            saveHealth();
            renderChannels();
          }
          probeStatus.textContent = modeTag + " " + done + "/" + targets.length +
            " · 可播 " + okCount + " · 异常 " + deadCount +
            (unknownCount ? " · 未确认 " + unknownCount : "");
        }
      }
      const workers = [];
      for (let i = 0; i < CONCURRENCY && i < targets.length; i++) workers.push(worker());
      await Promise.all(workers);
      probing = false;
      probeBtn.hidden = false;
      stopProbeBtn.hidden = true;
      saveHealth();
      renderChannels();
      probeStatus.textContent = "检测完成(" + modeTag + ") " + done + "/" + targets.length +
        " · 可播 " + okCount + " · 异常 " + deadCount +
        (unknownCount ? " · 未确认 " + unknownCount : "");
    }

    function stopProbe() {
      probing = false;
      probeBtn.hidden = false;
      stopProbeBtn.hidden = true;
      if (activeBrowserProbe) activeBrowserProbe();
      probeStatus.textContent = "已停止检测";
    }

    probeBtn.addEventListener("click", runProbe);
    stopProbeBtn.addEventListener("click", stopProbe);
    clearHealthBtn.addEventListener("click", function() {
      health = {};
      saveHealth();
      renderChannels();
      probeStatus.textContent = "已清除检测状态";
    });
    channelSearch.addEventListener("input", renderChannels);
    filterSelect.addEventListener("change", renderChannels);

    function loadChannels() {
      try {
        const raw = localStorage.getItem(CHANNELS_KEY);
        const parsed = raw ? JSON.parse(raw) : [];
        return Array.isArray(parsed) ? parsed : [];
      } catch (e) {
        return [];
      }
    }

    function saveChannels() {
      try {
        localStorage.setItem(CHANNELS_KEY, JSON.stringify(allChannels));
      } catch (e) {}
    }

    function loadFavorites() {
      try {
        const raw = localStorage.getItem(FAV_KEY);
        const parsed = raw ? JSON.parse(raw) : [];
        return Array.isArray(parsed) ? parsed : [];
      } catch (e) {
        return [];
      }
    }

    function saveFavorites() {
      try {
        localStorage.setItem(FAV_KEY, JSON.stringify(favorites));
      } catch (e) {}
    }

    function isFavorite(url) {
      return favorites.indexOf(url) !== -1;
    }

    function toggleFavorite(url) {
      if (isFavorite(url)) {
        favorites = favorites.filter(function(u) { return u !== url; });
      } else {
        favorites.push(url);
      }
      saveFavorites();
      renderChannels();
    }

    function loadHistory() {
      try {
        const raw = localStorage.getItem(HISTORY_KEY);
        const parsed = raw ? JSON.parse(raw) : [];
        return Array.isArray(parsed) ? parsed.slice(0, HISTORY_MAX) : [];
      } catch (e) {
        return [];
      }
    }

    function saveHistory() {
      try {
        localStorage.setItem(HISTORY_KEY, JSON.stringify(playlistHistory.slice(0, HISTORY_MAX)));
      } catch (e) {
        // localStorage 不可用或已满时：播放历史仅保留在内存中
      }
    }

    function renderHistory() {
      historyItems.innerHTML = "";
      playlistHistory.forEach(function(item) {
        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = "history-item" + (item.id === activeHistoryId ? " active" : "");
        btn.textContent = item.name;
        btn.title = item.name + " (" + item.content.length + " 字符)";
        btn.addEventListener("click", function() {
          // 切换历史列表：以该列表为当前频道源，重新解析并渲染
          allChannels = [];
          parseChannelList(item.content, item.name, item.id, false);
          saveChannels();
          probeStatus.textContent = "已切换播放列表：" + item.name;
        });
        historyItems.appendChild(btn);
      });
    }

    function hashString(s) {
      let h = 2166136261;
      for (let i = 0; i < s.length; i++) {
        h ^= s.charCodeAt(i);
        h = Math.imul(h, 16777619);
      }
      return (h >>> 0).toString(36);
    }

    function rememberPlaylist(name, content, id) {
      const key = id || ("file:" + name + ":" + hashString(content));
      const existing = playlistHistory.find(function(x) { return x.id === key; });
      if (existing) {
        existing.content = content;
        existing.name = name;
        playlistHistory = playlistHistory.filter(function(x) { return x.id !== key; });
        playlistHistory.unshift(existing);
      } else {
        playlistHistory.unshift({ id: key, name: name, content: content });
      }
      if (playlistHistory.length > HISTORY_MAX) {
        playlistHistory = playlistHistory.slice(0, HISTORY_MAX);
      }
      activeHistoryId = key;
      saveHistory();
      renderHistory();
    }
    
    function showSpinner(show = true) {
      spinner.style.display = show ? "flex" : "none";
    }
    
    function playChannel(streamUrl) {
      console.log("加载流地址：" + streamUrl);
      saveLastChannel(streamUrl);
      showSpinner(true);
      // 影视点播时视频铺满播放器区域；切回直播频道时恢复完整画面居中
      document.body.classList.toggle("vod-playing", isVodPlay);
      if (!isVodPlay) { vodResumeTarget = null; renderChannels(); }

      // 有续播记录时，等元数据就绪后跳到上次的进度
      const resumeAt = isVodPlay ? vodResumeTarget : null;
      vodResumeTarget = null;
      const applyResume = function() {
        if (!resumeAt) return;
        try {
          if (video.duration && resumeAt < video.duration - 10) {
            video.currentTime = resumeAt;
            console.log("影视续播：从 " + Math.floor(resumeAt) + " 秒开始");
          }
        } catch (e) {}
      };
      if (resumeAt) video.addEventListener("loadedmetadata", applyResume, { once: true });

      if (hls) {
        hls.destroy();
        hls = null;
      }
      
      if (Hls.isSupported()) {
        hls = new Hls({ enableWorker: true });
        hls.loadSource(streamUrl);
        hls.attachMedia(video);
        hls.once(Hls.Events.MANIFEST_PARSED, () => {
          video.play().then(() => {
            showSpinner(false);
          }).catch(err => {
            console.error("播放出错：", err);
            showSpinner(false);
          });
        });
        hls.on(Hls.Events.ERROR, (event, data) => {
          console.error("HLS 错误：", data);
          showSpinner(false);
        });
      } else if (video.canPlayType("application/vnd.apple.mpegurl")) {
        video.src = streamUrl;
        video.play().then(() => {
          showSpinner(false);
        }).catch(err => {
          console.error("原生播放出错：", err);
          showSpinner(false);
        });
      } else {
        alert("当前浏览器不支持 HLS 视频流，请改用 Firefox 115 ESR 或 Chrome 109。");
        showSpinner(false);
      }
    }
    
    function parseChannelList(content, displayName, historyId, addToHistory) {
      if (addToHistory !== false) {
        const id = historyId || ("file:" + (displayName || "播放列表") + ":" + hashString(content));
        rememberPlaylist(displayName || "播放列表", content, id);
      } else {
        activeHistoryId = historyId || null;
        renderHistory();
      }
      channelListTitle.querySelector("span").textContent = displayName ? ("频道列表 · " + displayName) : "频道列表";
      const lines = content.split(/\r?\n/);
      let currentTitle = "";
      let added = 0;
      lines.forEach(line => {
        line = line.trim();
        if (!line) return;
        if (line.startsWith("#EXTINF")) {
          // 取逗号之后的文本作为频道名（缺省为「未命名频道」）
          const match = line.match(/,(.*)$/);
          currentTitle = match ? match[1].trim() : "未命名频道";
        } else if (line.startsWith("http")) {
          const streamUrl = line;
          const exists = allChannels.some(function(c) { return c.url === streamUrl; });
          if (!exists) {
            allChannels.push({ name: currentTitle || "未命名频道", url: streamUrl });
            added++;
          }
          currentTitle = "";
        }
      });
      renderChannels();
      saveChannels();
      console.log("加载 " + (displayName || "播放列表") + "：新增 " + added + " 个频道，累计 " + allChannels.length + " 个");
    }

    function makeChannelRow(ch) {
      const row = document.createElement("div");
      row.className = "channel";
      const title = document.createElement("span");
      title.className = "channel-title";
      title.textContent = ch.name;
      title.title = ch.name;
      const fav = document.createElement("button");
      fav.type = "button";
      fav.className = "fav-btn" + (isFavorite(ch.url) ? " fav-on" : "");
      fav.textContent = isFavorite(ch.url) ? "★" : "☆";
      fav.title = isFavorite(ch.url) ? "取消收藏" : "收藏频道";
      fav.addEventListener("click", function(e) {
        e.stopPropagation();
        toggleFavorite(ch.url);
      });
      const dot = document.createElement("span");
      const h = health[ch.url];
      dot.className = "health-dot" + (h ? " " + h : "");
      dot.title = healthLabel(h);
      row.appendChild(title);
      row.appendChild(fav);
      row.appendChild(dot);
      row.dataset.url = ch.url;
      row.addEventListener("click", function() {
        playChannel(ch.url);
        currentSelectedIndex = channels.indexOf(row);
        updateSelection();
      });
      return row;
    }

    function renderChannels() {
      channelsContainer.innerHTML = "";
      channels = [];
      currentSelectedIndex = -1;
      const keyword = (channelSearch.value || "").trim().toLowerCase();
      const filter = filterSelect.value;
      let visible = allChannels.filter(function(ch) {
        if (keyword && ch.name.toLowerCase().indexOf(keyword) === -1) return false;
        const h = health[ch.url];
        if (filter === "ok") return h === "ok";
        if (filter === "alive") return h !== "dead" && h !== "no_manifest" && h !== "no_segment" && h !== "no_video" && h !== "bad_url";
        if (filter === "dead") return !!h && h !== "ok" && h !== "unknown";
        if (filter === "fav") return isFavorite(ch.url);
        return true;
      });

      // 收藏频道默认置顶
      const favList = sortByHealthThenName(visible.filter(function(c) { return isFavorite(c.url); }));
      if (favList.length > 0) {
        const favSection = document.createElement("div");
        favSection.className = "fav-section";
        const label = document.createElement("div");
        label.className = "section-label";
        label.textContent = "★ 收藏频道 (" + favList.length + ")";
        favSection.appendChild(label);
        favList.forEach(function(ch) {
          const row = makeChannelRow(ch);
          favSection.appendChild(row);
          channels.push(row);
        });
        channelsContainer.appendChild(favSection);
      }
      visible = sortByHealthThenName(visible);
      const label = document.createElement("div");
      label.className = "section-label";
      label.textContent = "全部频道 (" + visible.length + ")";
      channelsContainer.appendChild(label);
      visible.forEach(function(ch) {
        const row = makeChannelRow(ch);
        channelsContainer.appendChild(row);
        channels.push(row);
      });
    }
    
    // 上传按钮：逐行解析粘贴的 URL（支持 .m3u / .m3u8 订阅地址），按行合并内容
    async function uploadUrls() {
      const urls = (urlInput.value || "").split(/\r?\n/)
        .map(s => s.trim()).filter(s => /^https?:\/\//i.test(s));
      if (!urls.length) {
        probeStatus.textContent = "请先粘贴一个或多个 http(s):// 播放列表 URL";
        return;
      }
      uploadBtn.disabled = true;
      uploadBtn.textContent = "上传中...";
      const contents = [];
      for (let i = 0; i < urls.length; i++) {
        const u = urls[i];
        try {
          const r = await fetch(u, { cache: "no-store" });
          if (!r.ok) throw new Error("HTTP " + r.status);
          const text = await r.text();
          const name = u.split("/").pop().split("?")[0] || ("url-" + (i + 1));
          parseChannelList(text, name, "url:" + u, true);
          contents.push(text);
          probeStatus.textContent = "已上传 " + (i + 1) + "/" + urls.length + "：" + name;
        } catch (e) {
          probeStatus.textContent = "上传失败 " + u + "：" + e.message;
        }
      }
      uploadBtn.disabled = false;
      uploadBtn.textContent = "上传";
      if (contents.length) probeStatus.textContent = "上传完成：" + contents.length + "/" + urls.length + " 个播放列表";
    }

    uploadBtn.addEventListener("click", uploadUrls);
    urlInput.addEventListener("keydown", function(e) {
      if (e.key === "Enter" && (e.ctrlKey || e.metaKey)) { e.preventDefault(); uploadUrls(); }
    });

    // 自动加载内置的默认播放列表，使频道列表立即显示
    (function autoLoadDefaultPlaylist() {
      if (location.protocol === "file:") return;
      fetch("/leisurelinux.m3u", { cache: "no-store" })
        .then(function(r) { return r.ok ? r.text() : Promise.reject(r.status); })
        .then(function(content) {
          if (content && content.indexOf("#EXTM3U") !== -1) {
            parseChannelList(content, "leisurelinux.m3u", "builtin:leisurelinux.m3u", true);
          }
        })
        .catch(function() {});
    })();
    renderHistory();
    renderChannels();
    (function autoPlayLast() {
      if (!autoPlayToggle.checked) return;
      const lastUrl = getLastChannel();
      if (!lastUrl || !allChannels.some(function(c) { return c.url === lastUrl; })) return;
      setTimeout(function() {
        playChannel(lastUrl);
        const rows = channelsContainer.querySelectorAll(".channel");
        for (let i = 0; i < rows.length; i++) {
          if (rows[i].dataset.url === lastUrl) { currentSelectedIndex = i; updateSelection(); break; }
        }
      }, 300);
    })();
    
    function updateSelection() {
      channels.forEach((channel, index) => {
        if (index === currentSelectedIndex) {
          channel.classList.add("selected");
          channel.scrollIntoView({ behavior: "smooth", block: "nearest" });
        } else {
          channel.classList.remove("selected");
        }
      });
    }
    
    /********** 键盘快捷键事件 **********/
    document.addEventListener("keydown", function(e) {
      // 正在输入（频道搜索 / 影视搜索 / 订阅 URL）时不触发快捷键
      const tag = ((e.target && e.target.tagName) || "").toUpperCase();
      if (tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT") {
        if (e.key === "Escape") e.target.blur();
        return;
      }
      // "l" 聚焦 URL 输入框
      if (e.key.toLowerCase() === "l") {
        e.preventDefault();
        urlInput.focus();
        return;
      }
      
      // 频道列表上下选择（仅直播 tab 生效）
      if (channels.length > 0 && activeTab === "live") {
        if (e.key === "ArrowDown") {
          e.preventDefault();
          currentSelectedIndex = (currentSelectedIndex + 1) % channels.length;
          updateSelection();
          return;
        }
        if (e.key === "ArrowUp") {
          e.preventDefault();
          currentSelectedIndex = (currentSelectedIndex - 1 + channels.length) % channels.length;
          updateSelection();
          return;
        }
        if (e.key === "Enter") {
          e.preventDefault();
          if (currentSelectedIndex >= 0 && currentSelectedIndex < channels.length) {
            channels[currentSelectedIndex].click();
          }
          return;
        }
      }
      
      // 播放器键盘控制
      if (e.key === " ") { // 空格：暂停 / 继续
         e.preventDefault();
         video.paused ? video.play() : video.pause();
      } else if (e.key === "+" || e.key === "=") { // 增大音量
         e.preventDefault();
         video.volume = Math.min(video.volume + 0.1, 1);
      } else if (e.key === "-") { // 减小音量
         e.preventDefault();
         video.volume = Math.max(video.volume - 0.1, 0);
      } else if (e.key.toLowerCase() === "m") { // 静音切换
         e.preventDefault();
         video.muted = !video.muted;
      } else if (e.key.toLowerCase() === "f") { // 全屏切换
         e.preventDefault();
         if (!document.fullscreenElement) {
            video.requestFullscreen ? video.requestFullscreen() : (video.webkitRequestFullscreen && video.webkitRequestFullscreen());
         } else {
            document.exitFullscreen ? document.exitFullscreen() : (document.webkitExitFullscreen && document.webkitExitFullscreen());
         }
      } else if (e.key.toLowerCase() === "p") { // 画中画切换
         e.preventDefault();
         if (document.pictureInPictureElement) {
            document.exitPictureInPicture().catch(err => console.error(err));
         } else {
            video.requestPictureInPicture ? video.requestPictureInPicture().catch(err => console.error(err)) : null;
         }
      }
    });
    
    /********** 手柄 / 遥控器支持（带防抖） **********/
    const debounceDelay = 250;
    // 记录各模拟按键上次触发时间，用于防抖
    const debounceTimes = {
      ArrowUp: 0,
      ArrowDown: 0,
      Enter: 0,
      " ": 0,
      m: 0,
      f: 0,
      p: 0,
      l: 0, // 聚焦订阅地址输入框
      // 音量增减由 RT 和 LT 扳机键控制
      volUp: 0,
      volDown: 0
    };
    
    function simulateKeyEvent(key) {
      const event = new KeyboardEvent("keydown", { key: key, bubbles: true });
      document.dispatchEvent(event);
    }
    
    function pollGamepad() {
      const gamepads = navigator.getGamepads ? navigator.getGamepads() : [];
      if (gamepads[0]) {
        const gp = gamepads[0];
        let now = Date.now();
        // 方向键上 → 上一频道
        if (gp.buttons[12] && gp.buttons[12].pressed) {
          if (now - debounceTimes["ArrowUp"] > debounceDelay) {
            simulateKeyEvent("ArrowUp");
            debounceTimes["ArrowUp"] = now;
          }
        }
        // 方向键下 → 下一频道
        if (gp.buttons[13] && gp.buttons[13].pressed) {
          if (now - debounceTimes["ArrowDown"] > debounceDelay) {
            simulateKeyEvent("ArrowDown");
            debounceTimes["ArrowDown"] = now;
          }
        }
        // A 键（索引 0）→ 确认 / 播放
        if (gp.buttons[0] && gp.buttons[0].pressed) {
          if (now - debounceTimes["Enter"] > debounceDelay) {
            simulateKeyEvent("Enter");
            debounceTimes["Enter"] = now;
          }
        }
        // B 键（索引 1）→ 空格（暂停 / 继续）
        if (gp.buttons[1] && gp.buttons[1].pressed) {
          if (now - debounceTimes[" "] > debounceDelay) {
            simulateKeyEvent(" ");
            debounceTimes[" "] = now;
          }
        }
        // LT（索引 6）→ 减小音量
        if (gp.buttons[6] && gp.buttons[6].pressed) {
          if (now - debounceTimes["volDown"] > debounceDelay) {
            simulateKeyEvent("-");
            debounceTimes["volDown"] = now;
          }
        }
        // RT（索引 7）→ 增大音量
        if (gp.buttons[7] && gp.buttons[7].pressed) {
          if (now - debounceTimes["volUp"] > debounceDelay) {
            simulateKeyEvent("+");
            debounceTimes["volUp"] = now;
          }
        }
        // X 键（索引 2）→ 静音切换
        if (gp.buttons[2] && gp.buttons[2].pressed) {
          if (now - debounceTimes["m"] > debounceDelay) {
            simulateKeyEvent("m");
            debounceTimes["m"] = now;
          }
        }
        // Y 键（索引 3）→ 全屏切换
        if (gp.buttons[3] && gp.buttons[3].pressed) {
          if (now - debounceTimes["f"] > debounceDelay) {
            simulateKeyEvent("f");
            debounceTimes["f"] = now;
          }
        }
        // LB（索引 4）→ 聚焦订阅地址输入框
        if (gp.buttons[4] && gp.buttons[4].pressed) {
          if (now - debounceTimes["l"] > debounceDelay) {
            simulateKeyEvent("l");
            debounceTimes["l"] = now;
          }
        }
        // Back 键（索引 8）→ 画中画切换
        if (gp.buttons[8] && gp.buttons[8].pressed) {
          if (now - debounceTimes["p"] > debounceDelay) {
            simulateKeyEvent("p");
            debounceTimes["p"] = now;
          }
        }
      }
      requestAnimationFrame(pollGamepad);
    }
    
    window.addEventListener("gamepadconnected", function(e) {
      console.log("Gamepad collegato:", e.gamepad);
    });
    if (navigator.getGamepads) {
      requestAnimationFrame(pollGamepad);
    }
    
    video.addEventListener("playing", () => showSpinner(false));
    video.addEventListener("waiting", () => showSpinner(true));

    /********** 影视（VOD）面板：搜索采集站 → 选集 → 复用 playChannel 播放（@LeisureLinux） **********/
    let activeTab = "live";
    let vodItems = [];
    let vodPlaying = null;   // { url, site, from } —— 当前正在播放的源/集，用于高亮
    const VOD_RECENT_KEY = "uuPlayerVodRecent";
    const VOD_RECENT_MAX = 5;
    let vodRecentList = loadVodRecent();
    let vodPreferredSource = "";   // 最近一次播放的「源名·线路」，用于把该来源排最顶
    const livePanels = [
      channelListTitle,
      ...document.querySelectorAll(".organize-bar"),
      probeStatus,
      channelsContainer,
      document.querySelector(".playlist-history")
    ].filter(Boolean);

    function switchTab(tab) {
      if (activeTab === "vod" && tab === "live" && isVodPlay) {
        rememberVodProgress(video.currentSrc || video.src, video.currentTime, video.duration);
        isVodPlay = false;
        vodPlaying = null;
      }
      activeTab = tab;
      const isVod = tab === "vod";
      livePanels.forEach(function(el) { el.style.display = isVod ? "none" : ""; });
      if (fileInputBar) fileInputBar.style.display = isVod ? "none" : "";
      vodPanel.hidden = !isVod;
      tabLive.classList.toggle("active", !isVod);
      tabVod.classList.toggle("active", isVod);
      if (isVod) {
        renderVodRecent();
        setTimeout(function() { vodSearchInput.focus(); }, 0);
      }
    }
    tabLive.addEventListener("click", function() { switchTab("live"); });
    tabVod.addEventListener("click", function() { switchTab("vod"); });

    // 仅 Win7 的 exe 会返回 TLS12_MISSING；其他 OS / 网页版 / Linux 版不受影响
    async function checkTls12() {
      if (probeMode !== "backend") return;
      if (navigator.userAgent.indexOf("Windows NT 6.1") === -1) return;
      try {
        const resp = await fetch("/api/ping", { cache: "no-store" });
        const text = await resp.text();
        if (text.indexOf("TLS12_MISSING") !== -1) {
          vodStatus.textContent = "提示：系统未启用 TLS 1.2，部分影视源可能无法播放，请安装 KB3140245 并重启电脑（详见 Win7 说明）";
        }
      } catch (e) {}
    }
    vodPanel.addEventListener("click", function() { checkTls12(); });

    async function vodSearch() {
      const wd = (vodSearchInput.value || "").trim();
      if (!wd) { vodStatus.textContent = "请输入片名"; return; }
      vodSearchBtn.disabled = true;
      vodStatus.textContent = "搜索中…";
      vodDetail.hidden = true;
      vodResults.hidden = false;
      vodRecent.hidden = true;
      vodResults.innerHTML = "";
      try {
        const resp = await fetch("/api/vod/search?wd=" + encodeURIComponent(wd), { cache: "no-store" });
        const data = await resp.json();
        vodItems = (data.items || []).map(sortItemSources);
        const sites = data.sites || [];
        const okN = sites.filter(function(s) { return s.ok; }).length;
        const failed = sites.filter(function(s) { return !s.ok; }).map(function(s) { return s.name; });
        vodStatus.textContent = "源 " + okN + "/" + sites.length + " 可用 · " + (data.took_ms || 0) + "ms · 找到 " + vodItems.length + " 部" +
          (failed.length ? " · 失败：" + failed.join("、") : "");
        renderVodResults();
      } catch (e) {
        vodStatus.textContent = "搜索失败：" + e.message;
      }
      vodSearchBtn.disabled = false;
    }

    // 把最近播放过的来源（site/from）排到该影片的来源列表最顶上
    function sortItemSources(item) {
      if (!vodPreferredSource || !item.sources || item.sources.length < 2) return item;
      const sorted = item.sources.slice().sort(function(a, b) {
        const ka = (a.site || "") + " · " + (a.from || "");
        const kb = (b.site || "") + " · " + (b.from || "");
        const pa = ka === vodPreferredSource ? 0 : 1;
        const pb = kb === vodPreferredSource ? 0 : 1;
        return pa - pb;
      });
      return Object.assign({}, item, { sources: sorted });
    }

    function loadVodRecent() {
      try {
        const raw = localStorage.getItem(VOD_RECENT_KEY);
        const arr = raw ? JSON.parse(raw) : [];
        return Array.isArray(arr) ? arr.slice(0, VOD_RECENT_MAX) : [];
      } catch (e) { return []; }
    }
    function saveVodRecent() {
      try { localStorage.setItem(VOD_RECENT_KEY, JSON.stringify(vodRecentList)); } catch (e) {}
    }
    function sourceKey(src) {
      return src ? ((src.site || "") + " · " + (src.from || "")) : "";
    }
    function addVodRecent(entry) {
      vodRecentList = vodRecentList.filter(function(x) {
        return !(x.url === entry.url && x.site === entry.site && x.from === entry.from);
      });
      vodRecentList.unshift(entry);
      if (vodRecentList.length > VOD_RECENT_MAX) vodRecentList.length = VOD_RECENT_MAX;
      saveVodRecent();
      renderVodRecent();
    }
    function renderVodRecent() {
      vodRecent.innerHTML = "";
      if (!vodRecentList.length) { vodRecent.hidden = true; return; }
      vodRecent.hidden = false;
      const head = document.createElement("div");
      head.className = "vod-recent-head";
      const lbl = document.createElement("span");
      lbl.textContent = "最近观看 (" + vodRecentList.length + ")";
      const clear = document.createElement("button");
      clear.type = "button";
      clear.className = "vod-recent-clear";
      clear.textContent = "清空";
      clear.addEventListener("click", function(e) {
        e.stopPropagation();
        vodRecentList = [];
        saveVodRecent();
        renderVodRecent();
      });
      head.appendChild(lbl);
      head.appendChild(clear);
      vodRecent.appendChild(head);
      vodRecentList.forEach(function(r) {
        const row = document.createElement("div");
        row.className = "vod-recent-item";
        const name = document.createElement("span");
        name.className = "vod-recent-name";
        name.textContent = r.name + (r.ep ? " · " + r.ep : "");
        name.title = r.name + (r.ep ? " " + r.ep : "");
        const site = document.createElement("span");
        site.className = "vod-recent-site";
        site.textContent = r.site || "";
        row.appendChild(name);
        row.appendChild(site);
        row.addEventListener("click", function() {
          vodPlaying = { url: r.url, site: r.site || "", from: r.from || "" };
          vodPreferredSource = sourceKey(r);
          isVodPlay = true;
          const proxyUrl = "/api/vod/proxy?url=" + encodeURIComponent(r.url);
          const resumeAt = getVodResumeTime(proxyUrl);
          vodResumeTarget = resumeAt > 0 ? resumeAt : null;
          playChannel(proxyUrl);
          vodStatus.textContent = "正在播放：" + r.name + (r.ep ? " " + r.ep : "");
          // 重新渲染详情，让当前播放高亮生效
          if (vodDetail && !vodDetail.hidden && vodDetailItem) showVodDetail(vodDetailItem);
          addVodRecent(r);
        });
        vodRecent.appendChild(row);
      });
    }

    function renderVodResults() {
      vodResults.innerHTML = "";
      if (!vodItems.length) {
        const empty = document.createElement("div");
        empty.className = "vod-card-meta";
        empty.textContent = "没有找到结果：换个关键词，或采集站暂时不可用";
        vodResults.appendChild(empty);
        return;
      }
      vodItems.forEach(function(item) {
        const card = document.createElement("div");
        card.className = "vod-card";
        const img = document.createElement("img");
        img.className = "vod-poster";
        img.loading = "lazy";
        img.referrerPolicy = "no-referrer";
        img.addEventListener("error", function() { img.style.visibility = "hidden"; });
        if (item.pic) img.src = item.pic; else img.style.visibility = "hidden";
        const body = document.createElement("div");
        body.className = "vod-card-body";
        const title = document.createElement("div");
        title.className = "vod-card-title";
        title.textContent = item.name;
        title.title = item.name;
        const meta = document.createElement("div");
        meta.className = "vod-card-meta";
        const parts = [];
        if (item.year) parts.push(item.year);
        if (item.remarks) parts.push(item.remarks);
        meta.textContent = parts.join(" · ");
        const badgeRow = document.createElement("div");
        badgeRow.className = "vod-card-meta";
        const badge = document.createElement("span");
        badge.className = "vod-badge";
        badge.textContent = item.sources.length + " 源";
        const epCount = item.sources.reduce(function(m, s) { return Math.max(m, s.episodes.length); }, 0);
        const epSpan = document.createElement("span");
        epSpan.textContent = "最多 " + epCount + " 集";
        badgeRow.appendChild(badge);
        badgeRow.appendChild(epSpan);
        body.appendChild(title);
        body.appendChild(meta);
        body.appendChild(badgeRow);
        card.appendChild(img);
        card.appendChild(body);
        card.addEventListener("click", function() { showVodDetail(item); });
        vodResults.appendChild(card);
      });
    }

    let vodDetailItem = null;
    function showVodDetail(item) {
      vodDetailItem = item;
      vodResults.hidden = true;
      vodRecent.hidden = true;
      vodDetail.hidden = false;
      vodDetail.innerHTML = "";
      vodDetail.scrollTop = 0;
      const head = document.createElement("div");
      head.className = "vod-detail-head";
      const back = document.createElement("button");
      back.type = "button";
      back.className = "vod-back-btn";
      back.textContent = "← 返回";
      back.addEventListener("click", function() { vodDetail.hidden = true; vodResults.hidden = false; });
      const title = document.createElement("div");
      title.className = "vod-detail-title";
      title.textContent = item.name + (item.year ? " (" + item.year + ")" : "");
      head.appendChild(back);
      head.appendChild(title);
      vodDetail.appendChild(head);
      sortItemSources(item).sources.forEach(function(src) {
        const label = document.createElement("div");
        label.className = "vod-source-label";
        label.dataset.site = src.site || "";
        label.dataset.from = src.from || "";
        label.textContent = src.site + (src.from ? " · " + src.from : "") + " · " + src.episodes.length + " 集";
        vodDetail.appendChild(label);
        const eps = document.createElement("div");
        eps.className = "vod-episodes";
        src.episodes.forEach(function(ep) {
          const b = document.createElement("button");
          b.type = "button";
          b.className = "vod-ep";
          b.dataset.url = ep.url;
          b.dataset.site = src.site || "";
          b.dataset.from = src.from || "";
          b.textContent = ep.ep || "播放";
          b.title = ep.url;
          b.addEventListener("click", function() { playVod(ep.url, item.name + " " + (ep.ep || ""), src, ep); });
          eps.appendChild(b);
        });
        vodDetail.appendChild(eps);
      });
      markVodPlaying();
    }

    // 高亮「当前播放的源标题」和「当前这一集」
    function markVodPlaying() {
      const labels = vodDetail.querySelectorAll(".vod-source-label");
      labels.forEach(function(el) {
        const on = !!vodPlaying && el.dataset.site === vodPlaying.site && el.dataset.from === vodPlaying.from;
        el.classList.toggle("playing", on);
      });
      const eps = vodDetail.querySelectorAll(".vod-ep");
      eps.forEach(function(el) {
        const on = !!vodPlaying && el.dataset.url === vodPlaying.url &&
                   el.dataset.site === vodPlaying.site && el.dataset.from === vodPlaying.from;
        el.classList.toggle("playing", on);
        if (on) el.scrollIntoView({ block: "center" });
      });
    }

    let isVodPlay = false;
    let vodResumeTarget = null;   // 续播的目标进度（秒），仅在播放 VOD 时生效
    const VOD_PROGRESS_KEY = "uuPlayerVodProgress";
    const VOD_PROGRESS_MAX = 50;

    function loadVodProgress() {
      try {
        const raw = localStorage.getItem(VOD_PROGRESS_KEY);
        const obj = raw ? JSON.parse(raw) : null;
        return obj && typeof obj === "object" ? obj : {};
      } catch (e) { return {}; }
    }
    function saveVodProgress(map) {
      try { localStorage.setItem(VOD_PROGRESS_KEY, JSON.stringify(map)); } catch (e) {}
    }
    function vodProgressKey(url) {
      // 去掉 /api/vod/proxy?url=... 外壳，以真实片源地址作为进度键
      const prefix = "/api/vod/proxy?url=";
      if (url && url.indexOf(prefix) === 0) {
        try { return decodeURIComponent(url.slice(prefix.length)); } catch (e) {}
      }
      return url || "";
    }
    function getVodResumeTime(url) {
      const map = loadVodProgress();
      const p = map[vodProgressKey(url)];
      return p && typeof p.time === "number" && p.time > 1 ? p.time : 0;
    }
    function rememberVodProgress(url, time, duration) {
      if (!isVodPlay || !url || !time || !duration || !isFinite(time) || !isFinite(duration)) return;
      if (duration < 10) return;
      // 看完（只剩 10 秒或已到末尾）则清除记录，下次从头播放
      if (time >= duration - 10 || time / duration > 0.98) {
        const map = loadVodProgress();
        delete map[vodProgressKey(url)];
        saveVodProgress(map);
        return;
      }
      const key = vodProgressKey(url);
      const map = loadVodProgress();
      map[key] = { time: Math.floor(time), duration: Math.floor(duration), at: Date.now() };
      const keys = Object.keys(map);
      if (keys.length > VOD_PROGRESS_MAX) {
        keys.sort(function(a, b) { return (map[a].at || 0) - (map[b].at || 0); });
        keys.slice(0, keys.length - VOD_PROGRESS_MAX).forEach(function(k) { delete map[k]; });
      }
      saveVodProgress(map);
    }

    // 定时保存播放进度（每 5 秒一次，并在暂停/切换/退出时补存）
    setInterval(function() {
      if (isVodPlay && !video.paused && video.currentTime > 0) {
        rememberVodProgress(video.currentSrc || video.src, video.currentTime, video.duration);
      }
    }, 5000);
    video.addEventListener("pause", function() {
      if (isVodPlay) rememberVodProgress(video.currentSrc || video.src, video.currentTime, video.duration);
    });
    video.addEventListener("seeked", function() {
      if (isVodPlay) rememberVodProgress(video.currentSrc || video.src, video.currentTime, video.duration);
    });
    window.addEventListener("pagehide", function() {
      if (isVodPlay) rememberVodProgress(video.currentSrc || video.src, video.currentTime, video.duration);
    });

    function playVod(url, label, src, ep) {
      isVodPlay = true;
      const site = (src && src.site) || "";
      const from = (src && src.from) || "";
      vodPlaying = { url: url, site: site, from: from, label: label || "" };
      vodPreferredSource = sourceKey(src);
      const proxyUrl = "/api/vod/proxy?url=" + encodeURIComponent(url);
      const resumeAt = getVodResumeTime(proxyUrl);
      vodResumeTarget = resumeAt > 0 ? resumeAt : null;
      playChannel(proxyUrl);
      const parts = (label || "").split(" ");
      const epName = (ep && ep.ep) || (parts.length > 1 ? parts.slice(1).join(" ") : "");
      const movieName = (vodDetailItem && vodDetailItem.name) || parts[0] || "";
      vodStatus.textContent = "正在播放：" + (label || "");
      addVodRecent({
        name: movieName,
        ep: epName,
        url: url,
        site: site,
        from: from
      });
      markVodPlaying();
    }

    renderVodRecent();
    vodSearchBtn.addEventListener("click", vodSearch);
    vodSearchInput.addEventListener("keydown", function(e) {
      if (e.key === "Enter") { e.preventDefault(); vodSearch(); }
    });
    function updateVodClear() { vodClearBtn.hidden = !vodSearchInput.value; }
    vodSearchInput.addEventListener("input", updateVodClear);
    vodClearBtn.addEventListener("click", function() {
      vodSearchInput.value = "";
      updateVodClear();
      vodStatus.textContent = "";
      vodResults.innerHTML = "";
      vodSearchInput.focus();
    });
    updateVodClear();

    // 移动端横屏：只显示视频窗口，隐藏所有菜单与工具栏；转回竖屏自动恢复
    (function setupLandscapeFullscreen() {
      function update() {
        const isTouch = ("ontouchstart" in window) || navigator.maxTouchPoints > 0;
        const landscape = window.innerWidth > window.innerHeight;
        const small = Math.min(window.innerWidth, window.innerHeight) <= 820;
        document.body.classList.toggle("landscape-fullscreen", isTouch && small && landscape);
      }
      window.addEventListener("resize", update);
      window.addEventListener("orientationchange", function() { setTimeout(update, 120); });
      update();
    })();
