//! UU-Player core implementation: embedded web assets, HTTP server handlers, VOD aggregation.

use axum::{
    extract::{Query, State},
    http::{header, StatusCode},
    response::{IntoResponse, Response},
};
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::sync::{Arc, Mutex};
use tokio::sync::RwLock;
use std::time::{Duration, Instant};
use tokio::task::JoinSet;

const INDEX_HTML: &[u8] = include_bytes!("../assets/index.html");
const CORE_JS: &[u8] = include_bytes!("../assets/core.js");
const HLS_MIN_JS: &[u8] = include_bytes!("../assets/hls.min.js");
const LOGO_PNG: &[u8] = include_bytes!("../assets/logo.png");
const STYLE_CSS: &[u8] = include_bytes!("../assets/style.css");
const DEFAULT_M3U: &[u8] = include_bytes!("../assets/leisurelinux.m3u");
const README_WIN7: &[u8] = include_bytes!("../assets/README-Win7.txt");

#[derive(Clone)]
pub(crate) struct AppState {
    pub(crate) last_activity: Arc<RwLock<Instant>>,
    pub(crate) vod: Arc<VodState>,
}

#[derive(Deserialize)]
pub(crate) struct ProbeQuery {
    url: String,
}

pub(crate) async fn index_handler(State(state): State<AppState>) -> Response {
    *state.last_activity.write().await = Instant::now();
    
    (
        [(header::CONTENT_TYPE, "text/html; charset=utf-8")],
        INDEX_HTML,
    )
        .into_response()
}

pub(crate) async fn core_js_handler(State(state): State<AppState>) -> Response {
    *state.last_activity.write().await = Instant::now();
    
    (
        [(header::CONTENT_TYPE, "application/javascript; charset=utf-8")],
        CORE_JS,
    )
        .into_response()
}

pub(crate) async fn hls_js_handler(State(state): State<AppState>) -> Response {
    *state.last_activity.write().await = Instant::now();
    
    (
        [(header::CONTENT_TYPE, "application/javascript; charset=utf-8")],
        HLS_MIN_JS,
    )
        .into_response()
}

pub(crate) async fn logo_handler(State(state): State<AppState>) -> Response {
    *state.last_activity.write().await = Instant::now();
    
    ([(header::CONTENT_TYPE, "image/png")], LOGO_PNG).into_response()
}


/// Serve extra downloadable files (Win7 exe / zip / README) from IPTV_STATIC_DIR (default ./www).
/// Only flat file names are allowed — no subdirectories, no path traversal.
pub(crate) async fn static_fallback(uri: axum::http::Uri) -> Response {
    let path = uri.path().trim_start_matches('/');
    if path.is_empty() || path.contains("..") || path.contains('/') || path.contains('\\') {
        return (StatusCode::NOT_FOUND, "404 Not Found").into_response();
    }
    let dir = std::env::var("IPTV_STATIC_DIR").unwrap_or_else(|_| "www".to_string());
    let full = std::path::Path::new(&dir).join(path);
    match tokio::fs::read(&full).await {
        Ok(bytes) => {
            let ext = full
                .extension()
                .and_then(|e| e.to_str())
                .unwrap_or("")
                .to_lowercase();
            let ct = match ext.as_str() {
                "zip" => "application/zip",
                "exe" => "application/vnd.microsoft.portable-executable",
                "txt" | "md" => "text/plain; charset=utf-8",
                "m3u" | "m3u8" => "application/vnd.apple.mpegurl; charset=utf-8",
                "json" => "application/json; charset=utf-8",
                "html" => "text/html; charset=utf-8",
                "css" => "text/css; charset=utf-8",
                "js" => "application/javascript; charset=utf-8",
                "png" => "image/png",
                _ => "application/octet-stream",
            };
            ([(header::CONTENT_TYPE, ct)], bytes).into_response()
        }
        Err(_) => (StatusCode::NOT_FOUND, "404 Not Found").into_response(),
    }
}

pub(crate) async fn readme_win7_handler(State(state): State<AppState>) -> Response {
    *state.last_activity.write().await = Instant::now();
    ([(header::CONTENT_TYPE, "text/plain; charset=utf-8")], README_WIN7).into_response()
}

pub(crate) async fn default_m3u_handler(State(state): State<AppState>) -> Response {
    *state.last_activity.write().await = Instant::now();
    (
        [(header::CONTENT_TYPE, "application/vnd.apple.mpegurl; charset=utf-8")],
        DEFAULT_M3U,
    )
        .into_response()
}

pub(crate) async fn style_css_handler(State(state): State<AppState>) -> Response {
    *state.last_activity.write().await = Instant::now();
    (
        [(header::CONTENT_TYPE, "text/css; charset=utf-8")],
        STYLE_CSS,
    )
        .into_response()
}

pub(crate) async fn ping_handler(State(state): State<AppState>) -> impl IntoResponse {
    *state.last_activity.write().await = Instant::now();
    "UU-Player OK"
}

pub(crate) async fn probe_handler(
    State(state): State<AppState>,
    Query(params): Query<ProbeQuery>,
) -> Response {
    *state.last_activity.write().await = Instant::now();
    
    let url = &params.url;
    
    // Validate URL
    if !url.starts_with("http://") && !url.starts_with("https://") {
        return (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/json")],
            r#"{"status":"bad_url","message":"invalid url"}"#,
        )
            .into_response();
    }

    let client = reqwest::Client::builder()
        .danger_accept_invalid_certs(true)
        .timeout(Duration::from_secs(6))
        .build()
        .unwrap();

    // Fetch m3u8 manifest
    let resp = match client.get(url).send().await {
        Ok(r) => r,
        Err(_) => {
            return (
                StatusCode::OK,
                [(header::CONTENT_TYPE, "application/json")],
                r#"{"status":"dead","message":"connect failed","code":0}"#,
            )
                .into_response();
        }
    };

    if resp.status() != 200 {
        let code = resp.status().as_u16();
        return (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/json")],
            format!(r#"{{"status":"dead","code":{},"message":"http error"}}"#, code),
        )
            .into_response();
    }

    let body = match resp.text().await {
        Ok(b) => b,
        Err(_) => {
            return (
                StatusCode::OK,
                [(header::CONTENT_TYPE, "application/json")],
                r#"{"status":"no_manifest","code":200,"message":"cannot read body"}"#,
            )
                .into_response();
        }
    };

    // Check if it's a valid m3u8
    let trimmed = body.trim_start();
    if !trimmed.starts_with("#EXTM3U") || body.len() < 16 {
        return (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/json")],
            r#"{"status":"no_manifest","code":200,"message":"not an m3u8 playlist"}"#,
        )
            .into_response();
    }

    // Find first segment URL
    let mut seg_url = None;
    for line in body.lines() {
        let line = line.trim();
        if !line.is_empty() && !line.starts_with('#') {
            if line.starts_with("http://") || line.starts_with("https://") {
                seg_url = Some(line.to_string());
            } else {
                // Resolve relative URL
                let base = url.rsplit_once('/').map(|(b, _)| b).unwrap_or("");
                seg_url = Some(format!("{}/{}", base, line));
            }
            break;
        }
    }

    let seg_url = match seg_url {
        Some(u) => u,
        None => {
            return (
                StatusCode::OK,
                [(header::CONTENT_TYPE, "application/json")],
                r#"{"status":"no_manifest","code":200,"message":"empty playlist"}"#,
            )
                .into_response();
        }
    };

    // Fetch first segment
    let start = Instant::now();
    let seg_resp = match client.get(&seg_url).send().await {
        Ok(r) => r,
        Err(_) => {
            return (
                StatusCode::OK,
                [(header::CONTENT_TYPE, "application/json")],
                r#"{"status":"no_segment","code":200,"message":"segment connect failed"}"#,
            )
                .into_response();
        }
    };

    let elapsed_ms = start.elapsed().as_millis() as i64;

    if seg_resp.status() != 200 {
        return (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/json")],
            format!(
                r#"{{"status":"no_segment","code":{},"message":"segment unavailable"}}"#,
                seg_resp.status().as_u16()
            ),
        )
            .into_response();
    }

    let seg_bytes = match seg_resp.bytes().await {
        Ok(b) => b,
        Err(_) => {
            return (
                StatusCode::OK,
                [(header::CONTENT_TYPE, "application/json")],
                r#"{"status":"no_segment","code":200,"message":"cannot read segment"}"#,
            )
                .into_response();
        }
    };

    let size = seg_bytes.len();
    if size < 188 {
        return (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/json")],
            format!(
                r#"{{"status":"no_segment","code":200,"bytes":{},"ms":{},"message":"segment too small"}}"#,
                size, elapsed_ms
            ),
        )
            .into_response();
    }

    // Check if it's TS (starts with 0x47) or nested m3u8
    let is_ts = seg_bytes[0] == 0x47;
    let seg_text = String::from_utf8_lossy(&seg_bytes[..std::cmp::min(100, size)]);
    let is_m3u8 = seg_text.trim_start().starts_with("#EXTM3U");

    if is_ts {
        (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/json")],
            format!(
                r#"{{"status":"ok","kind":"ts","code":200,"bytes":{},"ms":{}}}"#,
                size, elapsed_ms
            ),
        )
            .into_response()
    } else if is_m3u8 {
        (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/json")],
            format!(
                r#"{{"status":"ok","kind":"m3u8","code":200,"bytes":{},"ms":{}}}"#,
                size, elapsed_ms
            ),
        )
            .into_response()
    } else {
        (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/json")],
            format!(
                r#"{{"status":"no_video","code":200,"bytes":{},"ms":{},"message":"segment is not TS/HLS"}}"#,
                size, elapsed_ms
            ),
        )
            .into_response()
    }
}
// ============================================================================
// 影视（VOD）聚合：采集站 = Apple CMS v10 的 /api.php/provide/vod 接口
// ============================================================================

const VOD_UA: &str = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36";

/// 内置默认源（vod-sources.json 缺失时使用）
const DEFAULT_VOD_SOURCES: &[(&str, &str)] = &[
    ("电影天堂", "https://caiji.dyttzyapi.com/api.php/provide/vod"),
    ("非凡资源", "https://api.ffzyapi.com/api.php/provide/vod"),
    ("光速资源", "https://api.guangsuapi.com/api.php/provide/vod"),
    ("素博资源", "https://subocaiji.com/api.php/provide/vod"),
    ("360资源", "https://360zy.com/api.php/provide/vod"),
    ("百度资源", "https://api.apibdzy.com/api.php/provide/vod"),
    ("无尽资源", "https://api.wujinapi.me/api.php/provide/vod"),
];

const VOD_CACHE_TTL: Duration = Duration::from_secs(300);
const VOD_SITE_TIMEOUT: Duration = Duration::from_secs(8);
const VOD_DISABLE_AFTER_FAILS: u32 = 3;
const VOD_DISABLE_FOR: Duration = Duration::from_secs(600);
const VOD_MAX_ITEMS: usize = 60;
const VOD_MAX_SOURCES_PER_ITEM: usize = 16;

#[derive(Clone, Serialize, Deserialize)]
struct VodSource {
    name: String,
    api: String,
    #[serde(default = "default_true")]
    enabled: bool,
}

fn default_true() -> bool {
    true
}

#[derive(Default)]
struct SiteHealth {
    fails: u32,
    disabled_until: Option<Instant>,
}

pub(crate) struct VodState {
    sources_path: String,
    sources: Vec<VodSource>,
    client: reqwest::Client,
    cache: Mutex<HashMap<String, (Instant, String)>>,
    health: Mutex<HashMap<String, SiteHealth>>,
}

impl VodState {
    pub(crate) fn new() -> Self {
        let path = std::env::var("IPTV_VOD_SOURCES").unwrap_or_else(|_| "vod-sources.json".to_string());
        let mut sources: Vec<VodSource> = std::fs::read_to_string(&path)
            .ok()
            .and_then(|t| serde_json::from_str::<Vec<VodSource>>(&t).ok())
            .unwrap_or_default();
        if sources.is_empty() {
            sources = DEFAULT_VOD_SOURCES
                .iter()
                .map(|(n, a)| VodSource {
                    name: n.to_string(),
                    api: a.to_string(),
                    enabled: true,
                })
                .collect();
        }
        let client = reqwest::Client::builder()
            .danger_accept_invalid_certs(true)
            .timeout(Duration::from_secs(20))
            .user_agent(VOD_UA)
            .build()
            .unwrap_or_else(|_| reqwest::Client::new());
        Self {
            sources_path: path,
            sources,
            client,
            cache: Mutex::new(HashMap::new()),
            health: Mutex::new(HashMap::new()),
        }
    }
}


/// 每次请求都重读 vod-sources.json，改完源不用重启
fn current_sources(state: &AppState) -> Vec<VodSource> {
    match std::fs::read_to_string(&state.vod.sources_path)
        .ok()
        .and_then(|t| serde_json::from_str::<Vec<VodSource>>(&t).ok())
    {
        Some(v) if !v.is_empty() => v,
        _ => state.vod.sources.clone(),
    }
}

#[derive(Serialize, Clone)]
struct VodEpisode {
    ep: String,
    url: String,
}

#[derive(Serialize, Clone)]
struct VodAggSource {
    site: String,
    from: String,
    episodes: Vec<VodEpisode>,
}

#[derive(Serialize, Clone)]
struct VodItem {
    name: String,
    year: String,
    remarks: String,
    pic: String,
    sources: Vec<VodAggSource>,
}

#[derive(Serialize, Clone)]
struct SiteReport {
    name: String,
    ok: bool,
    ms: u64,
    hits: usize,
    error: String,
}

#[derive(Serialize)]
struct VodSearchResp {
    items: Vec<VodItem>,
    sites: Vec<SiteReport>,
    took_ms: u64,
}

fn json_resp(status: StatusCode, body: String) -> Response {
    (
        status,
        [(header::CONTENT_TYPE, "application/json; charset=utf-8")],
        body,
    )
        .into_response()
}

fn urlencode(s: &str) -> String {
    let mut out = String::with_capacity(s.len() * 3);
    for b in s.bytes() {
        match b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => out.push(b as char),
            _ => out.push_str(&format!("%{:02X}", b)),
        }
    }
    out
}

fn resolve_url(base: &str, rel: &str) -> String {
    if rel.starts_with("http://") || rel.starts_with("https://") {
        return rel.to_string();
    }
    if let Some(rest) = rel.strip_prefix("//") {
        let scheme = if base.starts_with("https://") { "https:" } else { "http:" };
        return format!("{}//{}", scheme, rest);
    }
    let origin = match base.find("://") {
        Some(p) => match base[p + 3..].find('/') {
            Some(q) => &base[..p + 3 + q],
            None => base,
        },
        None => base,
    };
    if rel.starts_with('/') {
        return format!("{}{}", origin, rel);
    }
    let dir = match base.rfind('/') {
        Some(i) if i > 8 => &base[..=i],
        _ => base,
    };
    format!("{}{}", dir, rel)
}

/// 标题归一化：去掉标点/空白、全角转半角、转小写，用于相似度比较与去重
fn norm_title(s: &str) -> String {
    s.chars()
        .filter(|c| c.is_alphanumeric())
        .map(|c| {
            let code = c as u32;
            if (0xFF10..=0xFF19).contains(&code) {
                char::from_digit(code - 0xFF10, 10).unwrap_or(c)
            } else if (0xFF21..=0xFF3A).contains(&code) {
                char::from_u32(code - 0xFF21 + 'a' as u32).unwrap_or(c)
            } else if (0xFF41..=0xFF5A).contains(&code) {
                char::from_u32(code - 0xFF41 + 'a' as u32).unwrap_or(c)
            } else {
                c.to_ascii_lowercase()
            }
        })
        .collect()
}

/// 去掉查询词尾部的数字/年份/罗马数字，得到核心片名
/// 例："流浪地球2" -> "流浪地球", "赛博朋克2077" -> "赛博朋克"
fn core_query(q: &str) -> &str {
    let trimmed = q.trim_end_matches(|c: char| c.is_ascii_digit() || c == 'Ⅱ' || c == 'Ⅲ' || c == 'Ⅳ');
    if trimmed.len() >= 2 { trimmed } else { q }
}

/// 搜索相关性评分：0 表示不相关（会被过滤掉），分数越高越贴合关键字
fn vod_relevance(name: &str, wd: &str) -> u32 {
    let n = norm_title(name);
    let q = norm_title(wd);
    if n.is_empty() || q.is_empty() {
        return 0;
    }
    let penalty = |extra: usize| -> u32 { 1000_u32.saturating_sub(extra.min(500) as u32) };
    if n == q {
        return 10000;
    }
    if n.starts_with(&q) {
        return 9000 + penalty(n.len() - q.len());
    }
    if n.contains(&q) {
        return 8000 + penalty(n.len() - q.len());
    }
    // 查询词包含片名（如搜 "流浪地球2" 返回 "流浪地球"）：相关但不是首选
    if q.contains(&n) && n.len() >= 2 {
        return 2000 + penalty(q.len() - n.len());
    }
    // 核心片名命中（如 "流浪地球2" 的核心 "流浪地球"）
    let core = norm_title(core_query(wd));
    if !core.is_empty() && core != q && n.contains(&core) {
        let has_num = q.strip_prefix(&core)
            .map(|tail| !tail.is_empty() && n.contains(tail))
            .unwrap_or(false);
        return if has_num { 6000 } else { 1500 } + penalty(n.len().saturating_sub(core.len()));
    }
    // 其它情况：要求至少 2 字连续重合且覆盖查询词一半以上，否则判为无关
    let q_chars: Vec<char> = q.chars().collect();
    let n_chars: Vec<char> = n.chars().collect();
    let mut best = 0usize;
    for i in 0..q_chars.len() {
        for j in 0..n_chars.len() {
            let mut k = 0;
            while i + k < q_chars.len() && j + k < n_chars.len() && q_chars[i + k] == n_chars[j + k] {
                k += 1;
            }
            if k > best {
                best = k;
            }
        }
    }
    if best >= 2 && best * 2 >= q_chars.len() {
        return 500 + best as u32 * 10;
    }
    0
}

/// 解析 Apple CMS v10 搜索/详情返回，抽出可播的 m3u8 源与剧集
fn parse_maccms(body: &str, site: &str) -> Result<Vec<VodItem>, String> {
    let v: serde_json::Value =
        serde_json::from_str(body).map_err(|e| format!("JSON 解析失败: {}", e))?;
    let code = v.get("code").and_then(|c| c.as_i64()).unwrap_or(1);
    if code != 1 {
        let msg = v.get("msg").and_then(|m| m.as_str()).unwrap_or("接口返回错误");
        return Err(format!("{} (code {})", msg, code));
    }
    let list = v
        .get("list")
        .and_then(|l| l.as_array())
        .cloned()
        .unwrap_or_default();
    let mut out = Vec::new();
    for it in list {
        let name = it
            .get("vod_name")
            .and_then(|x| x.as_str())
            .unwrap_or("")
            .trim()
            .to_string();
        if name.is_empty() {
            continue;
        }
        let froms: Vec<&str> = it
            .get("vod_play_from")
            .and_then(|x| x.as_str())
            .unwrap_or("")
            .split("$$$")
            .collect();
        let urls: Vec<&str> = it
            .get("vod_play_url")
            .and_then(|x| x.as_str())
            .unwrap_or("")
            .split("$$$")
            .collect();
        let mut sources = Vec::new();
        for (i, u) in urls.iter().enumerate() {
            let from = froms.get(i).copied().unwrap_or("").to_string();
            let mut eps = Vec::new();
            for seg in u.split('#') {
                let seg = seg.trim();
                if seg.is_empty() {
                    continue;
                }
                let (ep, link) = match seg.split_once('$') {
                    Some((a, b)) => (a.trim().to_string(), b.trim().to_string()),
                    None => ("播放".to_string(), seg.to_string()),
                };
                if link.starts_with("http") && link.to_lowercase().contains("m3u8") {
                    eps.push(VodEpisode { ep, url: link });
                }
            }
            if !eps.is_empty() {
                sources.push(VodAggSource {
                    site: site.to_string(),
                    from,
                    episodes: eps,
                });
            }
        }
        if sources.is_empty() {
            continue;
        }
        out.push(VodItem {
            name,
            year: it.get("vod_year").and_then(|x| x.as_str()).unwrap_or("").to_string(),
            remarks: it.get("vod_remarks").and_then(|x| x.as_str()).unwrap_or("").to_string(),
            pic: it.get("vod_pic").and_then(|x| x.as_str()).unwrap_or("").to_string(),
            sources,
        });
    }
    Ok(out)
}

pub(crate) async fn vod_sources_handler(State(state): State<AppState>) -> Response {
    *state.last_activity.write().await = Instant::now();
    let now = Instant::now();
    let health = state.vod.health.lock().unwrap();
    let list: Vec<serde_json::Value> = current_sources(&state)
        .iter()
        .map(|s| {
            let h = health.get(&s.api);
            serde_json::json!({
                "name": s.name,
                "api": s.api,
                "enabled": s.enabled,
                "disabled": h.and_then(|x| x.disabled_until).map(|t| t > now).unwrap_or(false),
                "fails": h.map(|x| x.fails).unwrap_or(0),
            })
        })
        .collect();
    json_resp(
        StatusCode::OK,
        serde_json::json!({ "sources": list }).to_string(),
    )
}

#[derive(Deserialize)]
pub(crate) struct VodSearchQuery {
    wd: String,
}

pub(crate) async fn vod_search_handler(
    State(state): State<AppState>,
    Query(q): Query<VodSearchQuery>,
) -> Response {
    *state.last_activity.write().await = Instant::now();
    let wd = q.wd.trim().to_string();
    if wd.is_empty() {
        return json_resp(
            StatusCode::BAD_REQUEST,
            r#"{"error":"missing wd"}"#.to_string(),
        );
    }
    let key = wd.to_lowercase();
    {
        let cache = state.vod.cache.lock().unwrap();
        if let Some((t, body)) = cache.get(&key) {
            if t.elapsed() < VOD_CACHE_TTL {
                return json_resp(StatusCode::OK, body.clone());
            }
        }
    }
    let started = Instant::now();
    let now = Instant::now();
    let active: Vec<VodSource> = {
        let health = state.vod.health.lock().unwrap();
        current_sources(&state)
            .iter()
            .filter(|s| s.enabled)
            .filter(|s| match health.get(&s.api) {
                Some(h) => h.disabled_until.map(|t| t <= now).unwrap_or(true),
                None => true,
            })
            .cloned()
            .collect()
    };

    let mut set: JoinSet<(VodSource, Result<Vec<VodItem>, String>, u64)> = JoinSet::new();
    for src in active {
        let client = state.vod.client.clone();
        let wd2 = wd.clone();
        set.spawn(async move {
            let t0 = Instant::now();
            let url = format!(
                "{}/?ac=videolist&wd={}&pg=1",
                src.api.trim_end_matches('/'),
                urlencode(&wd2)
            );
            let r = tokio::time::timeout(VOD_SITE_TIMEOUT, async {
                let resp = client
                    .get(&url)
                    .send()
                    .await
                    .map_err(|e| format!("连接失败: {}", e))?;
                let status = resp.status();
                if !status.is_success() {
                    return Err(format!("HTTP {}", status.as_u16()));
                }
                let text = resp.text().await.map_err(|e| format!("读取失败: {}", e))?;
                Ok::<String, String>(text)
            })
            .await;
            let res = match r {
                Err(_) => Err("超时".to_string()),
                Ok(Err(e)) => Err(e),
                Ok(Ok(body)) => parse_maccms(&body, &src.name),
            };
            (src, res, t0.elapsed().as_millis() as u64)
        });
    }

    let mut items: HashMap<String, VodItem> = HashMap::new();
    let mut sites: Vec<SiteReport> = Vec::new();
    while let Some(joined) = set.join_next().await {
        let Ok((src, res, ms)) = joined else { continue };
        {
            let mut health = state.vod.health.lock().unwrap();
            let h = health.entry(src.api.clone()).or_default();
            match res {
                Ok(list) => {
                    h.fails = 0;
                    h.disabled_until = None;
                    sites.push(SiteReport {
                        name: src.name.clone(),
                        ok: true,
                        ms,
                        hits: list.len(),
                        error: String::new(),
                    });
                    for it in list {
                        if vod_relevance(&it.name, &wd) == 0 {
                            continue;
                        }
                        // 用归一化片名做聚合键：合并 "流浪地球2" 与 "流浪地球2(2023)" 等变体
                        let key = norm_title(&it.name);
                        match items.get_mut(&key) {
                            Some(ex) => {
                                // 显示更贴合关键字的标题
                                if vod_relevance(&it.name, &wd) > vod_relevance(&ex.name, &wd) {
                                    ex.name = it.name.clone();
                                }
                                if ex.pic.is_empty() {
                                    ex.pic = it.pic.clone();
                                }
                                if ex.year.is_empty() {
                                    ex.year = it.year.clone();
                                }
                                if ex.remarks.is_empty() {
                                    ex.remarks = it.remarks.clone();
                                }
                                for s in it.sources {
                                    let dup = ex
                                        .sources
                                        .iter()
                                        .any(|x| x.site == s.site && x.from == s.from);
                                    if !dup && ex.sources.len() < VOD_MAX_SOURCES_PER_ITEM {
                                        ex.sources.push(s);
                                    }
                                }
                            }
                            None => {
                                items.insert(key, it);
                            }
                        }
                    }
                }
                Err(e) => {
                    h.fails += 1;
                    if h.fails >= VOD_DISABLE_AFTER_FAILS {
                        h.fails = 0;
                        h.disabled_until = Some(Instant::now() + VOD_DISABLE_FOR);
                    }
                    sites.push(SiteReport {
                        name: src.name.clone(),
                        ok: false,
                        ms,
                        hits: 0,
                        error: e,
                    });
                }
            }
        }
    }

    let mut list: Vec<VodItem> = items.into_values().collect();
    // 先按标题与关键字的相关性排序，再按来源数量、年份排序
    list.sort_by(|a, b| {
        let ra = vod_relevance(&a.name, &wd);
        let rb = vod_relevance(&b.name, &wd);
        rb.cmp(&ra)
            .then(b.sources.len().cmp(&a.sources.len()))
            .then(b.year.cmp(&a.year))
            .then(a.name.cmp(&b.name))
    });
    list.truncate(VOD_MAX_ITEMS);
    sites.sort_by(|a, b| b.ok.cmp(&a.ok).then(a.name.cmp(&b.name)));

    let resp = VodSearchResp {
        items: list,
        sites,
        took_ms: started.elapsed().as_millis() as u64,
    };
    let body = serde_json::to_string(&resp).unwrap_or_else(|_| "{}".to_string());
    state
        .vod
        .cache
        .lock()
        .unwrap()
        .insert(key, (Instant::now(), body.clone()));
    json_resp(StatusCode::OK, body)
}

#[derive(Deserialize)]
pub(crate) struct VodProxyQuery {
    url: String,
    #[serde(default)]
    r: Option<String>,
}

fn rewrite_attr_uri(line: &str, base: &str, r: Option<&str>) -> String {
    if !(line.starts_with("#EXT-X-KEY") || line.starts_with("#EXT-X-MAP")) {
        return line.to_string();
    }
    if let Some(pos) = line.find("URI=\"") {
        let start = pos + 5;
        if let Some(end_rel) = line[start..].find('"') {
            let end = start + end_rel;
            let abs = resolve_url(base, &line[start..end]);
            let mut proxied = format!("/api/vod/proxy?url={}", urlencode(&abs));
            if let Some(rr) = r {
                if !rr.is_empty() {
                    proxied.push_str(&format!("&r={}", urlencode(rr)));
                }
            }
            let mut s = String::with_capacity(line.len() + 64);
            s.push_str(&line[..start]);
            s.push_str(&proxied);
            s.push_str(&line[end..]);
            return s;
        }
    }
    line.to_string()
}


/// 部分采集站把 JPEG 广告/封面拼在 TS 分片前面，并用 .jpeg 扩展名伪装。
/// 检测 JPEG SOI(FFD8) + EOI(FFD9)，剥掉前缀，只把后面的纯 MPEG-TS 交给 hls.js，
/// 避免老浏览器（Win7 Firefox 115 ESR / Chrome 109）的 MSE 报 bufferAppendError。
fn strip_jpeg_prefix(body: &[u8]) -> &[u8] {
    if body.len() < 16 || body[0] != 0xFF || body[1] != 0xD8 {
        return body;
    }
    // 从第一个 JPEG EOI 开始，找第一个连续 188 字节对齐的 TS 同步点 0x47。
    // 注意：TS 流内部的 PES 载荷也可能含 FFD9，所以绝不能取「最后一个」EOI。
    let mut eoi = None;
    for i in 2..body.len().saturating_sub(1) {
        if body[i] == 0xFF && body[i + 1] == 0xD9 {
            eoi = Some(i + 2);
            break;
        }
    }
    let start_from = match eoi {
        Some(x) => x,
        None => return body,
    };
    let limit = body.len().min(start_from + 4096);
    for i in start_from..limit {
        if body[i] == 0x47
            && i + 3 * 188 < body.len()
            && body[i + 188] == 0x47
            && body[i + 2 * 188] == 0x47
            && body[i + 3 * 188] == 0x47
        {
            return &body[i..];
        }
    }
    body
}

pub(crate) async fn vod_proxy_handler(
    State(state): State<AppState>,
    Query(q): Query<VodProxyQuery>,
) -> Response {
    eprintln!("[vod/proxy] 请求 {}", q.url);
    *state.last_activity.write().await = Instant::now();
    let url = q.url.trim().to_string();
    if !url.starts_with("http://") && !url.starts_with("https://") {
        return (StatusCode::BAD_REQUEST, "bad url").into_response();
    }
    let mut req = state.vod.client.get(&url);
    if let Some(r) = q.r.as_ref() {
        if !r.is_empty() {
            req = req.header(header::REFERER, r);
        }
    }
    let resp = match req.send().await {
        Ok(r) => { eprintln!("[vod/proxy] 上游状态 {}", r.status()); r }
        Err(e) => {
            let mut msg = e.to_string();
            let mut src = std::error::Error::source(&e);
            while let Some(s) = src {
                msg.push_str(" <- ");
                msg.push_str(&s.to_string());
                src = s.source();
            }
            return (StatusCode::BAD_GATEWAY, format!("upstream error: {}", msg)).into_response();
        }
    };
    let status = resp.status();
    if !status.is_success() {
        return (
            StatusCode::from_u16(status.as_u16()).unwrap_or(StatusCode::BAD_GATEWAY),
            format!("upstream {}", status.as_u16()),
        )
            .into_response();
    }
    let ct = resp
        .headers()
        .get(header::CONTENT_TYPE)
        .and_then(|v| v.to_str().ok())
        .unwrap_or("")
        .to_string();
    let body = match resp.bytes().await {
        Ok(b) => b,
        Err(e) => return (StatusCode::BAD_GATEWAY, format!("body error: {}", e)).into_response(),
    };
    let is_m3u8 = ct.contains("mpegurl") || body.starts_with(b"#EXTM3U");
    let body = if !is_m3u8 {
        let cleaned = strip_jpeg_prefix(&body);
        if cleaned.len() != body.len() {
            eprintln!("[vod/proxy] 剥离 JPEG 前缀 {} 字节，剩余 {} 字节 TS", body.len() - cleaned.len(), cleaned.len());
            axum::body::Bytes::copy_from_slice(cleaned)
        } else {
            body
        }
    } else {
        body
    };
    if is_m3u8 {
        let text = String::from_utf8_lossy(&body);
        let mut out = String::with_capacity(text.len() + 256);
        for line in text.lines() {
            let l = line.trim();
            if l.is_empty() {
                continue;
            }
            if l.starts_with('#') {
                out.push_str(&rewrite_attr_uri(line, &url, q.r.as_deref()));
                out.push('\n');
            } else {
                let abs = resolve_url(&url, l);
                let mut proxied = format!("/api/vod/proxy?url={}", urlencode(&abs));
                if let Some(rr) = q.r.as_ref() {
                    if !rr.is_empty() {
                        proxied.push_str(&format!("&r={}", urlencode(rr)));
                    }
                }
                out.push_str(&proxied);
                out.push('\n');
            }
        }
        return (
            StatusCode::OK,
            [(header::CONTENT_TYPE, "application/vnd.apple.mpegurl")],
            out,
        )
            .into_response();
    }
    let out_ct = if ct.is_empty() || ct.contains("image/jpeg") || ct.contains("image/") {
        "video/mp2t".to_string()
    } else {
        ct
    };
    Response::builder()
        .status(StatusCode::OK)
        .header(header::CONTENT_TYPE, out_ct)
        .body(axum::body::Body::from(body))
        .unwrap_or_else(|_| (StatusCode::INTERNAL_SERVER_ERROR, "build error").into_response())
}

#[cfg(test)]
mod tests {
    use super::{core_query, norm_title, vod_relevance};

    #[test]
    fn vod_relevance_ranks_exact_and_relevant_first() {
        let wd = "流浪地球2";
        let cases = [
            ("流浪地球2", 10000),
            ("流浪地球2(2023)", 9000),
            ("流浪地球2 电影", 9000),
            ("流浪地球", 2000),
            ("流浪地球3", 1500),
            ("地球最后三日", 0),
            ("流浪的地球人", 0),
            ("星际穿越", 0),
        ];
        for (name, expected) in cases {
            let s = vod_relevance(name, wd);
            assert!(s >= expected, "{} got {} (< {})", name, s, expected);
        }
        assert!(vod_relevance("流浪地球2", wd) > vod_relevance("流浪地球", wd));
        assert!(vod_relevance("流浪地球", wd) > vod_relevance("流浪地球3", wd));
        assert!(vod_relevance("流浪地球3", wd) > vod_relevance("地球最后三日", wd));
    }

    #[test]
    fn norm_title_and_core_query() {
        assert_eq!(norm_title("流浪地球2（2023）"), norm_title("流浪地球 2 2023"));
        assert_eq!(norm_title("ＡＢＣ１２３"), "abc123");
        assert_eq!(core_query("流浪地球2"), "流浪地球");
        assert_eq!(core_query("赛博朋克2077"), "赛博朋克");
    }
}
