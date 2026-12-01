# Configure Image Service

The image service resizes artwork from RomM and SteamGridDB before VitaShelf caches it on the Vita. It is separate from your RomM server.

## Use the default service

A fresh release installation configures the public HTTPS service automatically. No image-service key or manual authentication setup is required.

Open **Settings → Integrations → Image Service → Test connection** to check it.

## Use your own service

1. Deploy the [image proxy](../services/imageproxy/README.md).
2. In **Settings → Integrations → Image Service**, set **Host** to its reachable URL, including any non-default port.
3. Select **Test connection**.

Use HTTPS for public access. Plain HTTP is suitable only for a trusted private network. If using Dokploy/Traefik, a LAN IP is not interchangeable with the configured hostname: routing and exposed ports must also match.

**Expected result:** `/health` returns HTTP `200` with `ok`. The official service also checks its authentication session.

## What the settings do

| Setting | Purpose |
| --- | --- |
| Host / `image_proxy_url` | Artwork-service address. Both a host URL and the legacy `/image` suffix are supported. |
| `image_service_host` | Alternative INI key for entering a host without `/image`. |
| `image_install_id` | Locally generated installation identifier. Leave it alone; it is not a user-supplied API key or proof of a successful connection. |

Custom hosts use the launcher's unauthenticated mode. An authenticated deployment must be configured compatibly; pasting a RomM token here will not authenticate it.

## Bulk artwork synchronization

RomM metadata and SteamGridDB artwork sync send up to **six images per request**, including the final smaller batch. RomM covers and backgrounds share a batch; progress still counts catalog items, not images. Source downloads remain serial on the Vita. The service runs at most three transformations concurrently; this does not create Vita download threads.

The launcher derives `/v1/images/batch` from the configured `/image` endpoint, preserving a reverse-proxy prefix. For example, `https://host/prefix/image` uses `https://host/prefix/v1/images/batch`. The request uploads binary images rather than asking the service to fetch source URLs.

| Behavior | Result |
| --- | --- |
| Older service returns `404`, `405`, or `501` | Reuse the staged originals with `/image`; remember batch support is unavailable for the rest of that sync job. |
| Some images fail | Keep validated successes and retry only failed images once. A failed RomM background makes that item failed even when its cover succeeds. SteamGridDB stops after a failed batch, after accounting for all results already requested. |
| Official service authentication | Use the image session, never the RomM bearer. Refresh once after `401` or wait once after `429`; never retry anonymously. |
| Malformed or incomplete multipart response | Publish none of that response's images. Output IDs map only to local destinations. |
| Limits | Up to 8 MiB per compressed source, 4 MiB per transformed result, and 25 MiB per response. Temporary files are cleaned after each batch. |

Legacy custom-service credential forwarding is retained, but images with different source credentials are not combined in one request. Cached SteamGridDB covers still skip lookup and transformation. Batching reduces transform-request round trips; actual speed depends on network latency, source downloads, and the service. No benchmark improvement is assumed.

**Next:** [Configure SteamGridDB covers](configure_steamgriddb.md). Failures: [Problems and debugging](problems_debugging.md).
