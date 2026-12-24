# M3 incremental fixture

Stage these files **flat** in a fresh `0700` directory on the server as in
[the M2 smoke](../../../GALLIUM_M2_SMOKE.md). Do not install Tinos.

```bash
font=third_party/blink/web_tests/third_party/Tinos
files=(gallium/fixtures/m3/{serve.py,index.html,second.png}
       gallium/fixtures/m2/signal.png "$font"/{tinos-bold.ttf,LICENSE.txt})
```

Run `python3 -u serve.py` there. Wait for `listening http://127.0.0.1:38762/`
then open that exact URL in **one** server-side tab (960×540). Keep it active.
From another shell in the same directory, run `python3 serve.py ready`, then
`python3 serve.py paint`, etc., one at a time in table order. Only the local
Unix socket accepts commands. Use a trusted machine: other local processes can
reach the loopback page and interfere with its acknowledgements. Stop with Ctrl-C.

Require exit zero and `ok <step>`. The page checks font load, image decode and
size, image counts and scroll offset. It waits for animation completion where
applicable and two animation frames before acknowledging. This is **page state,
not remote presentation**. Correlate the export and wire traces with the client
present or explicit error before advancing. A GET or fixed delay is not evidence.
A failure or timeout (120 seconds) is not a rollback; restart with a fresh tab.

| Step | Expected cumulative change (CSS pixels) |
| --- | --- |
| ready | Navy, M2 flag, white Tinos “Gallium M3”, teal back and clipped amber front. Right strip amber above white. |
| paint | Back alone becomes pink. |
| transform | Back moves right from x=80 to 144. |
| clip | Front right edge retreats from x=720 to 640. Bottom remains y=476. |
| opacity | Front becomes half opaque over pink and navy. |
| scroll | Right strip scrolls up 136; white above teal, no scrollbar. |
| add | One new 96×96 cream square with blue cross at (656,60). |
| reuse | Same image at (784,60) while first remains visible. Check no asset resend. |
| remove | Both crosses gone; original flag remains. |
| animate | Finite transform moves back to x=208. Check intermediate updates or explicit unsupported state as well as endpoint. |
| burst | Stall receiver first. 240 animation frames of 960 changing rectangles, then grid gone and back lavender. Verify continued exports, bounded queues and convergence after resuming; repeat burst if needed. |
| unsupported | Red-to-transparent conic gradient on back: expect visible unsupported state, not offline or stale content. |
| restore | Gradient gone; recover the previous supported view. |
