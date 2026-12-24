// Older Bun versions return 200 for range requests to a Bun.file response.
function serveClip(name: string) {
  const clip = Bun.file(`${import.meta.dir}/${name}`);
  return async (request: Request) => {
    if (!await clip.exists()) return new Response(null, { status: 404 });
    const headers = new Headers({ 'Accept-Ranges': 'bytes', 'Content-Type': 'video/webm' });
    const range = request.headers.get('Range');
    if (!range) return new Response(clip, { headers });
    const match = /^bytes=(\d+)-(\d*)$/.exec(range);
    const start = Number(match?.[1]);
    const end = Math.min(Number(match?.[2] || clip.size - 1), clip.size - 1);
    if (!(start <= end)) {
      headers.set('Content-Range', `bytes */${clip.size}`);
      return new Response(null, { status: 416, headers });
    }
    headers.set('Content-Range', `bytes ${start}-${end}/${clip.size}`);
    return new Response(clip.slice(start, end + 1), { status: 206, headers });
  };
}

Bun.serve({
  hostname: '127.0.0.1',
  port: 38787,
  tls: Bun.env.TEST_TLS ? { key: Bun.file('server.key'), cert: Bun.file('server.pem') } : undefined,
  routes: {
    '/video.html': () => new Response(Bun.file(import.meta.dir + '/video.html')),
    '/clear.html': () => new Response(Bun.file(import.meta.dir + '/clear.html')),
    '/motion.webm': serveClip('motion.webm'),
    '/clear.webm': serveClip('clear.webm'),
    '/redirect': () => new Response(null, { status: 302, headers: { Location: '/clear.webm' } }),
  },
});
