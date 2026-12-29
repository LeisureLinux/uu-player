import UIKit
import WebKit

@main
class AppDelegate: UIResponder, UIApplicationDelegate {
    var window: UIWindow?

    func application(_ application: UIApplication,
                     didFinishLaunchingWithOptions launchOptions: [UIApplication.LaunchOptionsKey: Any]?) -> Bool {
        // Start embedded Rust axum server on 127.0.0.1:8099 in a background thread.
        DispatchQueue.global(qos: .userInitiated).async {
            uu_player_start_server()
        }

        let window = UIWindow(frame: UIScreen.main.bounds)
        let vc = WebViewController()
        window.rootViewController = vc
        window.makeKeyAndVisible()
        self.window = window
        return true
    }
}

final class WebViewController: UIViewController, WKNavigationDelegate {
    private var webView: WKWebView!

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .black

        let config = WKWebViewConfiguration()
        // 使用持久化的 WebsiteDataStore，确保 localStorage（播放进度/收藏/历史）在重启 App 后保留
        config.websiteDataStore = .default()
        let prefs = WKWebpagePreferences()
        prefs.allowsContentJavaScript = true
        config.defaultWebpagePreferences = prefs
        config.preferences.javaScriptCanOpenWindowsAutomatically = true
        config.preferences.javaScriptEnabled = true
        config.mediaTypesRequiringUserActionForPlayback = []
        config.allowsInlineMediaPlayback = true

        webView = WKWebView(frame: .zero, configuration: config)
        webView.navigationDelegate = self
        webView.backgroundColor = .black
        webView.isOpaque = false
        webView.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(webView)
        NSLayoutConstraint.activate([
            webView.topAnchor.constraint(equalTo: view.topAnchor),
            webView.bottomAnchor.constraint(equalTo: view.bottomAnchor),
            webView.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            webView.trailingAnchor.constraint(equalTo: view.trailingAnchor),
        ])

        // Server starts asynchronously; retry briefly until it answers.
        DispatchQueue.global(qos: .userInitiated).async {
            for _ in 0..<40 {
                if let url = URL(string: "http://127.0.0.1:8099/api/ping"),
                   (try? String(contentsOf: url, encoding: .utf8)) != nil {
                    break
                }
                Thread.sleep(forTimeInterval: 0.1)
            }
            DispatchQueue.main.async {
                self.webView.load(URLRequest(url: URL(string: "http://127.0.0.1:8099/")!))
            }
        }

        // App 进入后台时主动触发 pagehide，让 WKWebView 把播放进度写入 localStorage
        NotificationCenter.default.addObserver(
            forName: UIApplication.didEnterBackgroundNotification,
            object: nil,
            queue: .main
        ) { [weak self] _ in
            self?.webView.evaluateJavaScript("window.dispatchEvent(new Event('pagehide'));") { _, _ in }
        }
    }

    override var prefersStatusBarHidden: Bool { true }
    override var prefersHomeIndicatorAutoHidden: Bool { true }
}
