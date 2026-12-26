use anyhow::Result;
use uu_player::router;

#[tokio::main]
async fn main() -> Result<()> {
    let port = uu_player::PORT;
    let app = router();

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
        tokio::spawn(async move {
            loop {
                tokio::time::sleep(std::time::Duration::from_secs(10)).await;
                // No shared state needed here: simply exit if no request hit the server recently.
                if ACTIVITY.load(std::sync::atomic::Ordering::Relaxed) {
                    ACTIVITY.store(false, std::sync::atomic::Ordering::Relaxed);
                } else {
                    println!("Idle timeout reached, shutting down...");
                    std::process::exit(0);
                }
            }
        });
    }

    axum::serve(listener, app).await?;
    Ok(())
}

static ACTIVITY: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);
