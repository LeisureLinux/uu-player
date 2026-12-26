use anyhow::Result;
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::sync::RwLock;


#[tokio::main]
async fn main() -> Result<()> {
    let port = uu_player::PORT;
    let last_activity = Arc::new(RwLock::new(Instant::now()));
    let app = uu_player::router_with_activity(last_activity.clone());

    // Try to bind, if already in use just open browser and exit
    let addr = std::net::SocketAddr::from(([127, 0, 0, 1], port));
    let listener = match tokio::net::TcpListener::bind(addr).await {
        Ok(l) => l,
        Err(_) => {
            println!("UU-Player already running at http://127.0.0.1:{}", port);
            if std::env::var_os("DISPLAY").is_some() || std::env::var_os("WAYLAND_DISPLAY").is_some() {
                let _ = open::that(format!("http://127.0.0.1:{}/", port));
            }
            return Ok(());
        }
    };

    println!("UU-Player started at http://127.0.0.1:{}", port);

    let headless = std::env::var_os("DISPLAY").is_none() && std::env::var_os("WAYLAND_DISPLAY").is_none();

    // Open browser (skip on headless / server deployments)
    if !headless {
        if let Err(e) = open::that(format!("http://127.0.0.1:{}/", port)) {
            eprintln!("Failed to open browser: {}", e);
        }
    }

    // Idle timeout: desktop use exits after 180s without activity; servers (headless or
    // IPTV_NO_IDLE=1) stay up forever.
    let idle_exit = !headless && std::env::var_os("IPTV_NO_IDLE").is_none();
    if idle_exit {
        let activity = last_activity.clone();
        tokio::spawn(async move {
            loop {
                tokio::time::sleep(Duration::from_secs(10)).await;
                let last = *activity.read().await;
                if last.elapsed() > Duration::from_secs(180) {
                    println!("Idle timeout reached, shutting down...");
                    std::process::exit(0);
                }
            }
        });
    }

    axum::serve(listener, app).await?;
    Ok(())
}
