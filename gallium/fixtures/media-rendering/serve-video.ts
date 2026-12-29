// Older Bun versions return 200 for range requests to a Bun.file response.
function serveClip(name: string) {
  const clip = Bun.file(`${import.meta.dir}/${name}`);
  return async (request: Request) => {
    if (!await clip.exists()) return new Response(null, { status: 404 });
    const url = new URL(request.url);
    const test = url.pathname.match(/^\/(?:direct|audio)\/(\w+)\.webm$/)?.[1];
    const audio = name === 'audio.webm';
    const headers = new Headers({ 'Accept-Ranges': 'bytes',
      'Content-Type': audio && test !== 'mime' ? 'audio/webm' : 'video/webm' });
    if (test) {
      console.log(test, request.headers.get('Origin'), request.headers.get('Range'), clip.size);
      headers.set('Cache-Control', 'no-store');
      if (test !== 'missing') headers.set('Access-Control-Allow-Origin',
        test === 'wrong' ? 'https://invalid.test' : `https://clear.gallium.test:${url.port}`);
      if (test === 'credentials') headers.set('Access-Control-Allow-Credentials', 'true');
      if (test === 'redirect') {
        headers.set('Location', audio ? '/audio/ok.webm' : '/direct/ok.webm');
        return new Response(null, { status: 302, headers });
      }
    }
    const range = test === 'full' ? null : request.headers.get('Range');
    if (!range) return new Response(clip, { headers });
    const match = /^bytes=(\d+)-(\d*)$/.exec(range);
    const start = Number(match?.[1]);
    const last = test === 'split' && start === 0 ? 16383 : clip.size - 1;
    const end = Math.min(Number(match?.[2] || last), last);
    if (!(start <= end)) {
      headers.set('Content-Range', `bytes */${clip.size}`);
      return new Response(null, { status: 416, headers });
    }
    headers.set('Content-Range', `bytes ${start}-${end}/${clip.size}`);
    return new Response(clip.slice(start, end + 1), { status: 206, headers });
  };
}

// The pinned mux places some audio blocks before earlier video blocks.
// MSE requires monotonic block times. Reorder whole SimpleBlocks only.
function interleave(cluster: ArrayBuffer) {
  const data = new DataView(cluster);
  const start = 8 + (data.getUint8(7) & 0x7f); // after Cluster and Timecode
  const blocks = [];
  let pos = start;
  while (data.getUint8(pos) === 0xa3) {
    const short = data.getUint8(pos + 1) & 0x80;
    const size = short ? data.getUint8(pos + 1) & 0x7f : data.getUint16(pos + 1) & 0x3fff;
    const payload = pos + (short ? 2 : 3);
    const time = data.getInt16(payload + 1);
    blocks.push({ time, bytes: new Uint8Array(cluster, pos, payload + size - pos) });
    pos = payload + size;
    if (pos === cluster.byteLength) break;
  }
  const sorted = blocks.sort((a, b) => a.time - b.time).map(block => block.bytes);
  // Preserve the final BlockGroup, including Opus DiscardPadding.
  new Uint8Array(cluster).set(Buffer.concat(sorted), start);
}

// Only the authorized clear.webm has these initialization and Cluster extents.
async function serveUnit(request: Request) {
  const url = new URL(request.url);
  const unit = url.pathname.match(/^\/segments\/(init|[0-3])$/)?.[1];
  if (!unit || request.method !== 'GET' || request.headers.has('Range')) {
    return new Response(null, { status: 404 });
  }
  const clip = Bun.file(import.meta.dir + '/clear.webm');
  if (!await clip.exists() || clip.size !== 34187) return new Response(null, { status: 404 });
  const bytes = await clip.arrayBuffer();
  if (new Bun.CryptoHasher('sha256').update(bytes).digest('hex') !==
      '7c4f3ceaf408ecc88640d190c0ace227cb74a70c51e805a20ad43833948ddfaf') {
    return new Response(null, { status: 409 });
  }
  const offsets = [0, 686, 9554, 17774, 25834, 34110];
  const index = unit === 'init' ? 0 : Number(unit) + 1;
  const body = bytes.slice(offsets[index], offsets[index + 1]);
  if (index) interleave(body);
  console.log('segment', unit, request.headers.get('Origin'), body.byteLength);
  return new Response(body, { headers: {
    'Content-Type': 'video/webm', 'Cache-Control': 'no-store',
    'Access-Control-Allow-Origin': `https://clear.gallium.test:${url.port}`,
  } });
}

Bun.serve({
  hostname: '127.0.0.1',
  port: 38787,
  tls: Bun.env.TEST_TLS ? { key: Bun.file('server.key'), cert: Bun.file('server.pem') } : undefined,
  routes: {
    '/video.html': () => new Response(Bun.file(import.meta.dir + '/video.html')),
    '/audio.html': () => new Response(Bun.file(import.meta.dir + '/audio.html')),
    '/audio/:name': serveClip('audio.webm'),
    '/clear.html': () => new Response(Bun.file(import.meta.dir + '/clear.html')),
    '/segments.html': () => new Response(Bun.file(import.meta.dir + '/segments.html')),
    '/segments/:unit': serveUnit,
    '/motion.webm': serveClip('motion.webm'),
    '/clear.webm': serveClip('clear.webm'),
    '/direct/:name': serveClip('clear.webm'),
    '/redirect': () => new Response(null, { status: 302, headers: { Location: '/clear.webm' } }),
  },
});
