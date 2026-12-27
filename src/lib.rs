//! UU-Player core: embedded web assets + axum HTTP server + VOD aggregation.
//! Used both by the desktop binary and by the Android JNI library.

use axum::{routing::get, Router};
use std::net::SocketAddr;
use std::sync::Arc;
use std::time::Instant;
use tokio::sync::RwLock;

mod lib_impl;

pub const PORT: u16 = 8099;

/// Build the axum router with all embedded assets and API endpoints.
pub fn router() -> Router {
    router_with_activity(Arc::new(RwLock::new(Instant::now())))
}

/// Build router with a caller-owned activity timestamp (desktop binary uses it for idle timeout).
pub fn router_with_activity(last_activity: Arc<RwLock<Instant>>) -> Router {
    let state = lib_impl::AppState {
        last_activity,
        vod: Arc::new(lib_impl::VodState::new()),
    };
    Router::new()
        .route("/", get(lib_impl::index_handler))
        .route("/index.html", get(lib_impl::index_handler))
        .route("/core.js", get(lib_impl::core_js_handler))
        .route("/hls.min.js", get(lib_impl::hls_js_handler))
        .route("/logo.png", get(lib_impl::logo_handler))
        .route("/style.css", get(lib_impl::style_css_handler))
        .route("/leisurelinux.m3u", get(lib_impl::default_m3u_handler))
        .route("/README-Win7.txt", get(lib_impl::readme_win7_handler))
        .route("/api/probe", get(lib_impl::probe_handler))
        .route("/api/ping", get(lib_impl::ping_handler))
        .route("/api/vod/sources", get(lib_impl::vod_sources_handler))
        .route("/api/vod/search", get(lib_impl::vod_search_handler))
        .route("/api/vod/proxy", get(lib_impl::vod_proxy_handler))
        .fallback(lib_impl::static_fallback)
        .with_state(state)
}

/// Bind and serve on 127.0.0.1:8099 forever (used by Android JNI on a dedicated thread).
pub async fn serve_forever() -> std::io::Result<()> {
    let listener = tokio::net::TcpListener::bind(SocketAddr::from(([127, 0, 0, 1], PORT))).await?;
    axum::serve(listener, router()).await
}

#[cfg(target_os = "ios")]
#[no_mangle]
pub extern "C" fn uu_player_start_server() {
    static STARTED: std::sync::Once = std::sync::Once::new();
    STARTED.call_once(|| {
        std::thread::spawn(|| {
            let rt = match tokio::runtime::Builder::new_multi_thread()
                .enable_all()
                .build()
            {
                Ok(rt) => rt,
                Err(e) => {
                    eprintln!("UU-Player tokio runtime error: {}", e);
                    return;
                }
            };
            if let Err(e) = rt.block_on(serve_forever()) {
                eprintln!("UU-Player server error: {}", e);
            }
        });
    });
}

#[cfg(target_os = "android")]
#[no_mangle]
pub extern "system" fn Java_com_leisurelinux_uuplayer_MainActivity_startServer(
    _env: jni::JNIEnv,
    _class: jni::objects::JClass,
) {
    // Singleton: return if the server thread is already running.
    static STARTED: std::sync::Once = std::sync::Once::new();
    STARTED.call_once(|| {
        std::thread::spawn(|| {
            let rt = match tokio::runtime::Builder::new_multi_thread()
                .enable_all()
                .build()
            {
                Ok(rt) => rt,
                Err(e) => {
                    eprintln!("UU-Player tokio runtime error: {}", e);
                    return;
                }
            };
            if let Err(e) = rt.block_on(serve_forever()) {
                eprintln!("UU-Player server error: {}", e);
            }
        });
    });
}
