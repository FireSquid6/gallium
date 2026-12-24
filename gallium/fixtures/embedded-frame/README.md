# Cross-site frame smoke check

From the checkout root on the browser host, start one loopback server:

```sh
python3 -u -m http.server 38785 --bind 127.0.0.1 --directory gallium/fixtures/embedded-frame
```

After the listening message, launch a fresh browser with `--site-per-process`
(on the server for Gallium, also use `--vmodule=tabs=1,compose=1` for this test). Open `http://127.0.0.1:38785/` at 100% zoom.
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
   Require `slots=1/1/0` in the same view for the parent, middle and leaf,
   with different simultaneous sandboxed renderer PIDs on each adjacent hop.
   Parent and leaf may share a PID. The purple middle starts at (48,120),
   green leaf at (80,176), clipped to 336×152. The amber parent label at
   (352,256) must cover green, purple and navy in that order. No red strip.
6. **Update leaf** twice, observing Revision 1 and 2. Only the leaf document
   changes. Require a new wire commit on the 400×240 leaf export without
   waiting for another parent export. Repeat the two resize cycles and reset
   from step 3. Here the middle changes 500×360 → 416×280, leaf 400×240 →
   384×232, and the content and label move down 32px. Revision 2 persists.
7. **Toggle leaf** removes green but keeps purple; toggle back to Revision 0,
   then update to 1. **Remove middle** leaves only slate under the label;
   **Reinsert middle** restores both frames at Revision 0. Return to `/`
   and require the original direct-child fixture at Revision 0.

8. Open `http://127.0.0.1:38785/partial.html` wide. Two green children
   should reach Revision 0. The log can show `partial frame: pending` before
   the first matching export; this transition is also tested without timing
   dependencies in `OnlyKnownCurrentEmptySlotsCanBeOmitted`.
9. **Update left** to Revision 1, then **Block left**. The child uses an
   opaque conic gradient, ineligible for the root-only
   [sweep placeholder](../sweep/README.md). Require `partial frame: unsupported`, a
   **Partial rendering** status, and gray replacing only the left green
   rectangle. No child text, old green, or red strip may remain there. The
   parent label must still cross the gray edge. **Update right** twice; the
   right revision must advance to 2 without affecting the gray slot. Reset
   with Ctrl+Shift+R; verify the same partial page and status at `base=0`.
10. **Restore left**: green Revision 1 and no partial warning. Block again,
    then **Remove left**: only slate remains under the label; the warning
    clears. **Reinsert left**: green Revision 0. The right stays at 2.

## Cross-site input

With that server still running, open `http://127.0.0.1:38785/input.html`.
The three rows are root (blue), direct (green) and nested (pink). Click
**Click** once in each, focus its field and type distinct text. Check the
gold focus highlight, each row's own count and text, and the aggregate tab
title. Click the two **Cover** buttons over the child rows: only the root
then direct status should change to `cover`. Wheel down inside pink, then
inside the green strip above pink. Expect `nested bottom`, then `direct
bottom`, with the root still at zero. Reverse in the opposite order.
**Replace** must restore empty child fields without clearing the root.

Run `python3 -B gallium/server/frame_input_test.py HOST BUILD_ID` against
the disposable matched pair for the same routes, replacement, held press,
observer and takeover checks. It synchronizes on wire paint and fixture
reports, not elapsed time. The loopback fixture logs event names, lengths
and scroll offsets, not typed text. Stop the fixture with Ctrl-C. Run
`out/Gallium/gallium_server_unittests` for generation, pending and omitted
slots, clip containment and aggregate budget checks. This checks ordinary
embedding, not provider challenges.

Gallium resolves up to two direct widget edges in the live primary tree.
The browser matches the authenticated renderer and exact LocalSurfaceId
(token and both sequences) to one widget, then supplies its FrameSinkId.
At each hop the private slot's range end must match a direct child of the
embedding widget. A pending or explicitly unsupported capture can leave a
marked gray slot only if the live child viewport also matches. Missing,
stale, deeper or mismatched edges fail closed; a fresh matching export
restores the view. The initial scope is DSF 1, matching bounds and
ordinary flat layers. No surface IDs or page pixels go to the client.
