# Small-file smoke test

Use an unused service socket, the private transient server and strict SSH
setup in [M3](../../../GALLIUM_M3_SMOKE.md), with matching current binaries.
Run `python3 -Bu server.py` in this fixture directory on the server. It binds
only 127.0.0.1:38795. Verify the server's `/` response before testing.

From the checkout run `python3 -Bu gallium/server/files_test.py HOST BUILD_ID`.
This exercises real forwarded input, invalid replies, observer, takeover,
exact 65,536-byte transfers, interrupted body and navigation cancellation.
The fixture must see one GET for `/short`, no range retry. Check the server's
`/run/user/$(id -u)/gallium` contains just the socket after destruction.

For the desktop path, create a fresh `adm` workspace. In its private home
write `fixture.bin` using Python `bytes(range(256)) * 256`. Launch the real
Wayland client via `adm exec`, connect through the verified alias and create
and select a new session. Navigate to `http://127.0.0.1:38795/`.

1. At **Files ready**, click **Choose File**. Wait for a separate native
   **Upload one file to http://127.0.0.1:38795** window. Click Cancel; wait
   for the **Cancelled** title and verify no upload POST or staging file.
2. Reopen, choose Home and select `fixture.bin`. Wait for **Exact fixture.bin**
   and `POST /check` 204. Verify a single 0700 staging directory and a unique
   mode-0600 file under the service runtime path. Compare hashes.
3. Click **Download 64 KiB**. Confirm the native Save dialog has no suggested
   path despite the traversal header. While it is open, verify staging still
   contains only the upload. Cancel and repeat. Choose `downloaded.bin` in the
   workspace home and click Save. Require **File saved**, `cmp` equality and
   mode 0600. Both files' SHA-256 must be
   `7daca2095d0438260fa849183dfc67faa459fdf4936e1bc91eec6b281b27e4c2`.
4. Click **Oversize** and **Redirect**. Check fixture GETs and no save dialog
   or additional staging. Reload; wait for **Files ready** and verify cleanup.
   Save logs and screenshots, destroy only your workspace, stop the transient
   units and remove the disposable server directory.

Use window titles, presented page state, request logs and filesystem events,
not sleeps. No application forwarding, remote desktop, CDP or sandbox changes.
