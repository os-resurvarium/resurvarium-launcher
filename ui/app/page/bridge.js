// The page's link to the native side (ui_bridge.cpp); outside WebView2 both directions are silent.

function webview() {
  return window.chrome && window.chrome.webview;
}

export function send(cmd, extra = {}) {
  const view = webview();
  if (view) {
    view.postMessage({cmd, ...extra});
  }
}

export function listen(handler) {
  const view = webview();
  if (view) {
    view.addEventListener('message', event => handler(event.data));
  }
}
