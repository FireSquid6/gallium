# M7: reconnect over OpenSSH

## Build and isolate

**Historical M7 setup.** For current work use the [full fork build and isolated staging](GALLIUM_BUILD.md), not the original server account below.

Follow [M6](GALLIUM_M6_SMOKE.md) with a fresh private `m7.XXXXXXXX` directory, a unique build ID, and the same [two-page fixture](gallium/fixtures/m6/README.md). Mirror the current sources only after exclusive workspace handoff. Require GN check, protocol, client and bridge tests, including fake-time expiry and backoff. Stage a disposable sibling of the M1 runtime with the verified sandbox helper, fresh profile, loopback HTTP and transient units. Never start the installed service. Verify the bridge hash, deployed runtime, socket, HTTP bind and desktop loopback refusal.

Run against **only** that server:

```bash
for probe in lifecycle control reconnect; do
  python3 -Bu "gallium/server/${probe}_test.py" firesquid@minibox-one "$pair" || exit 1
done
```

Require all PASS lines. The last probe deliberately resumes while the original connection still owns two tabs. Require observer state, both claims released and EOF on the old stream. The destroyed attachment must not match a new session with the old name.

## Synchronizing a real link break

Use two new `adm` workspaces A and B. In A only, put a private executable named `ssh` first on the launched client's PATH. This is a one-shot barrier **before** OpenSSH, not a replacement transport. Export `E` (private evidence path) and `REAL_SSH` (absolute system `ssh` path resolved before changing PATH) to that client. Create `mkfifo "$E/gate"`. Example wrapper:

```bash
#!/bin/bash
set -eu
if [[ -e $E/armed ]]; then
  rm "$E/armed"
  echo "retry gated $$" >> "$E/events"
  read -r mode < "$E/gate"
  if [[ $mode == attention ]]; then
    set -- -oHostKeyAlias=m7-disposable.invalid "$@"
  fi
fi
echo $$ > "$E/peer"
exec "$REAL_SSH" "$@"
```

For each drop, `touch "$E/armed"`. Match the recorded SSH PID and bridge argv to the local established socket (`ss -ntpH`), then match all four address/port fields to `SSH_CONNECTION` in the remote bridge's `/proc/PID/environ`. Require exactly one match, same user, exact bridge path. Terminate **only** this bridge. Wait for the browser PID's release/detach journal records, A's offline screenshot and `retry gated` event. Complete the offline actions before `echo normal > "$E/gate"`. Check the browser journal by PID, client `present` log and screenshots, not elapsed time. On resume require a fresh base-zero update, never a revived claim. Don't read the FIFO from any other process.

## Desktop sequence and recorded results

Evidence: `/data/gallium/m7.GdqSj3X4/`, build `m7.GdqSj3X4a`. `build`, `stage`, `start-server`, `ui`, `drop`, `bin/ssh`, `s` and `events` retain commands and ordering. `a.build` passed GN check, 17 protocol, 22 client and 5 bridge tests. `a.sources` identifies the final tree; `current.sha` supersedes the server entry in `a.sha` after relink. An initial staging restart used a missing shell variable; that transient unit was stopped by verified invocation and the interrupted probes rerun under the named unit. Use `current.start`, `current.check`, `final.journal`, `sandbox`, `desktop`, `http` and `{A,B}.apps.log` for the gate.

1. A creates M7 and navigates to `http://127.0.0.1:38762/`. B selects M7 as observer. Click (128,189) and press x in A. `A.live.png`: one click, key and pointer pairs 1/1. Drop A. `A.offline.png`, `A.attempted.png`: repeat the click and x offline. In B open a second tab (`B.another.png`). Release the gate. `A.restored.png`: A observes the original **unclaimed** live view 10, not B's view 11. Claim 1 released before detach; commit 45 base zero. Repeat input as observer, take control, require unchanged counters (`A.retake.png`). One fresh click and x produce 2/2 (`B.two.png`).
2. Drop A again and repeat offline input. B takes control of view 10 and performs one click and x. Require claim 2 release before claim 3. Release A: `B.three.png`, `A.observed.png` both show 3/3, A observer, B still controller. Commit 53 base zero.
3. Drop A. B closes only view 10. Release A. `A.missing.png`: previous tab missing, choose a tab, only `about:blank` available. B navigates to `/index.html`. `A.updated.png`: the list changes to M6 B without selecting it. Click that tab. `A.chosen.png`: observer on view 11, commit 57 base zero.
4. Drop A. B confirms **Destroy for everyone** and returns to the picker (`B.destroyed.png`). Release A. `A.gone.png`: session gone/server restarted/ID expired, Return to sessions. `B.empty.png`: no replacement.
5. Create M7Restart explicitly in B. Connect A to it, drop A, and use `echo attention > "$E/gate"` instead. Preflight the unique unknown host-key alias with strict batch SSH to the same host; require exit 255 and host key verification failure (`unknown`). Do not edit trust or accept any key. `A.attention.png`: host key warning, no automatic redial. B remains live. Return A to the picker manually and reconnect normally.
6. `A.restartBefore.png`: observer on live view 12. Arm A, **stop the transient server** and verify absent socket. `A.restarting.png` shows offline, while ungated B gets the missing-service instruction (`B.stopped.png`, `stopped`). Start only the test server manually with the same build and profile. Verify new PID and invocation (`restart`), then release A. `A.restarted.png`: terminal missing-session/incarnation message. B manually reconnects: `B.after.png` shows an empty list. Neither client created a session.

The renderer checks showed nested PIDs, NoNewPrivs 1 and Seccomp 2. No unsupported frames or raster guard failures. Copy logs, destroy both workspaces, remove the FIFO, stop only the owned transient units and remove only their disposable runtime. `cleanup` confirms absent socket and HTTP listener, M1 bridge unchanged and installed service inactive.
