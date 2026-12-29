# Opt-in anonymous image retries

The server switch `--gallium-image-retry` enables extra network requests. It is
**off by default**. The picker cannot choose a URL or turn it on. Retrying can
reveal another visit, IP address and the page's `Origin` to an image host. A
query-free path can still identify a visitor. The anonymous rendition can differ
from the original even at the same dimensions. Do not enable this when those
tradeoffs are unacceptable. **Retry pixels are not exportable.** The decoded
substitute does not have the selected original generator's browser receipt;
even a successful, equally sized retry remains protected.

Only already painted, complete ordinary opaque HTML images in the outermost
active document qualify. The backing resource must still match the element,
image content, request ID, original URL and origin. Only static JPEG, PNG and
WebP with default orientation, no density correction and at most 512 pixels per
axis qualify. No CSS, SVG, canvas or video path participates. Both origins must
use default-port HTTPS, with a public destination address. No URL credentials,
fragment, redirects, service-worker response, private/no-store original or
arbitrary query. The sole query exception is the literal
`utm_source=en.wikipedia.org&utm_campaign=parser&utm_content=thumbnail` from
`https://en.wikipedia.org` to `https://thumb.wikimedia.org` under
`/wikipedia/commons/thumb/`. Nothing is stripped, normalized or appended by
Gallium. This exception only permits an attempt, not pixel access.

`ImagePainter` posts work outside paint. A document supplement retains at most
12 attempts, one per exact URL (including failures), two active at once. Only
the first eligible element for a URL gets a hint. Each asynchronous transfer has
a 60-second cancellation task and a 512 KiB body limit. An excessive declared
length or a chunk crossing the limit cancels the loader; this is a renderer body
limit, not a bound on transport overhead or bytes already in flight. The normal
exporter's per-draw and aggregate limits still apply.

Blink's `RawResource` provides non-load-blocking incremental callbacks. The
request uses the owning document's fetcher, `IMAGE` context (`img-src`), image
destination, CORS, credentials omit, no referrer, redirect error, skip service
worker and no-store. It bypasses preload matching and Blink memory-cache lookup,
eviction and insertion, and does not register resource timing. The browser
network service must deliver a real `kCors` response, not an opaque response
with a promising header. No permission, DOM attribute, original resource or
readback bit changes. The independently decoded result is never assigned to a
page image. A matching repaint attaches a revocable hint to one local draw copy;
Gallium export rejects it as a substitute. Replacement, removal and document teardown
cancel work. Unsafe or ineligible draws retain the normal redaction/failure
behavior. There is no wire or client change.

## Disposable fixture

Run `python3 -B gallium/server/image_retry_test.py BRIDGE BUILD_ID off` against
a disposable local server, then `on` against a fresh server with
`--gallium-image-retry=loopback-test`. This test-only value replaces the public
URL policy with two distinct HTTP origins on literal `127.0.0.1`, requiring a
loopback response. It never enables public retries. `BRIDGE` must be an
executable pointing only to that private server's runtime. The fixture starts
its own two loopback HTTP listeners and uses explicit response gates. Its page
blocks `connect-src` and permits only the image origin under `img-src`.
