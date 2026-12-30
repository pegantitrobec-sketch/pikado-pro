// Pikado Pro Service Worker (network-first za aplikacijo, nikoli ne predpomni Firebase/Drive/AppsScript!)
const CACHE_NAME = "pikado-pro-v6";
const SHELL = ["./", "./index.html", "./manifest.json", "./icon.svg"];

self.addEventListener("install", (e) => {
  e.waitUntil(
    caches.open(CACHE_NAME).then((c) => c.addAll(SHELL)).catch(() => {})
  );
  self.skipWaiting();
});

self.addEventListener("activate", (e) => {
  e.waitUntil(
    caches.keys().then((keys) =>
      Promise.all(keys.filter((k) => k !== CACHE_NAME).map((k) => caches.delete(k)))
    )
  );
  self.clients.claim();
});

self.addEventListener("fetch", (e) => {
  const url = e.request.url;
  if (
    e.request.method !== "GET" ||
    url.includes("firebasedatabase.app") ||
    url.includes("firebaseio.com") ||
    url.includes("drive.google.com") ||
    url.includes("googleusercontent.com") ||
    url.includes("script.google.com") ||
    url.includes("zip=") ||
    url.startsWith("ws:") ||
    url.startsWith("wss:")
  ) {
    return;
  }
  e.respondWith(
    fetch(e.request)
      .then((res) => {
        if (res && res.status === 200 && res.type === "basic") {
          const clone = res.clone();
          caches.open(CACHE_NAME).then((c) => c.put(e.request, clone)).catch(() => {});
        }
        return res;
      })
      .catch(() => caches.match(e.request).then((m) => m || caches.match("./index.html")))
  );
});
