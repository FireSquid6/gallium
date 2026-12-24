# M8 Next.js todo journey

Use a fresh private directory on the **server** under `~/gallium/` containing
`package.json`, `package-lock.json`, `next.config.mjs` and `pages/index.jsx`.
For a local fixture-only check use a scratch copy under `/data/gallium/` instead.
From that directory (tested with Node 24.22.3 and npm 11.19.1):

```sh
mkdir -p tmp cache
export TMPDIR="$PWD/tmp" XDG_CACHE_HOME="$PWD/cache" npm_config_cache="$PWD/cache/npm"
export NEXT_TELEMETRY_DISABLED=1
npm ci
npm run dev
```

Wait for `Ready`. In a second shell in the same directory check
`ss -ltn 'sport = :3000'` shows only `127.0.0.1:3000`. Open exactly
`http://localhost:3000/` in a controlled Gallium tab without forwarding or
rewriting. Expect title `Next Todo` and heading `Todo list`.

1. Click **Todo**, type `milk`, click **Add**. Expect `Open: milk`.
2. Click **Edit**. The field shows `milk` and **Add** becomes **Save**.
   Click the field, Ctrl+A, type `oat milk`, click **Save**.
   Expect one row, `Open: oat milk`.
3. Click **Complete**. Expect teal `Done: oat milk` and **Reopen**.
4. With the tab still open, change only the heading on the server:

   ```sh
   sed -i 's/Todo list/Updated list/' pages/index.jsx
   ```

   Without reloading, expect `Updated list` **and** `Done: oat milk`.
   State lives only in React memory; a full reload clears it. Restore with
   `sed -i 's/Updated list/Todo list/' pages/index.jsx`. Stop with Ctrl+C.

Local Chromium can exercise the same steps in disposable `adm`; this does not
verify Gallium rendering, input or transport.
