# Cross-site frame smoke check

From the checkout root on the browser host, start one loopback server:

```sh
python3 -u -m http.server 38785 --bind 127.0.0.1 --directory gallium/fixtures/embedded-frame
```

After the listening message, launch a fresh browser with `--site-per-process`
(on the server for Gallium, also use `--vmodule=tabs=1` for this test). Open `http://127.0.0.1:38785/` at 100% zoom.
Keep the literal hosts: `http://localhost:38785/child.html` is a different
site despite using the same listener. No security exceptions are needed.

Verify isolation separately. In stock Chromium press Shift+Esc and compare
**Process ID** for `Tab: Gallium frame parent` and its `Subframe: http://localhost…`.
For headless Gallium, check the browser's `gallium widget` lines for the
same view, both committed origins, `slots=1` on the parent and `slots=0` on
the child. Verify both logged PIDs are live sandboxed renderers in `/proc`.
Require distinct live renderer PIDs at the same time; counting processes or
seeing two GETs isn't proof. A reinsert may reuse a process.

Inspect actual client presentations after each action, not just requests,
titles or logs. Coordinates are CSS pixels from the content viewport origin.

1. Start wider than 700px. On navy, the slate clip starts at (32,112).
   The green `Child · localhost` and `Revision 0` panel starts at (64,128).
   Only 320×176 of the 400×240 frame is visible. No green past the clip or
   red `Outside clip` strip. Amber `Parent on top` spans x=288…463 at y=224…271,
   uninterrupted across the child's right edge onto navy.
2. Click **Update child** twice, waiting for `Revision 1` then `Revision 2`.
   Only the child changes its document. No click inside the frame, reload,
   resize or other nudge should be necessary.
3. Resize the controlling viewport to 640×480, then back, twice. With the
   current desktop chrome use `adm resize "$id" 656 599` and `1280 720`.
   Verify the child actually changes size (400×240 → 384×232 → 400×240) in
   the browser log. The clip, child and amber label move down 64px together
   and return. Require unchanged visible extent, overlap and revision, with
   no stale copy. Ctrl+Shift+R should restore the identical view at `base=0`.
4. **Remove child** leaves solid slate beneath the amber label, no green or
   child text. **Reinsert child** restores `Revision 0`, not 2. Update again
   and require `Revision 1`. Reject blank, stale or unsupported presentations.

5. Open `http://127.0.0.1:38785/nested.html` (127 → localhost → 127).
   Require **Unsupported rendering** with no prior content, not offline.
   Navigate to `/` again; require a fresh baseline with Revision 0.

Stop the fixture with Ctrl-C. Run `out/Gallium/gallium_server_unittests`
for generation, clip containment and aggregate budget checks. This checks
ordinary embedding, not provider challenges or cross-frame input.

Gallium resolves only direct child widgets in the tab's live primary tree.
The browser matches the authenticated renderer and exact LocalSurfaceId
(token and both sequences) to one widget, then supplies its FrameSinkId.
Only an exact match to the private slot's range end is eligible. Missing,
stale, nested or mismatched contributions fail closed; a fresh matching
export restores the view. The initial scope is DSF 1, matching bounds and
ordinary flat layers. No surface IDs or page pixels go to the client.
