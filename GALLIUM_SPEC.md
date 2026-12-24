# Gallium MVP: a remote Chromium browser with client-side rendering

## Problem Statement

Developers often run web apps on a remote Linux machine and need to interact with them as they exist on that machine, including apps bound to its `localhost`. Forwarding individual services makes the client responsible for recreating access to the remote environment. Remote desktop tools can show the remote browser, but they send screen pixels and do not offer the browser-specific attach and detach workflow Gallium is meant to provide.

Gallium should let a developer open a remote browser from a Linux desktop, leave its tabs running after disconnecting, and return to their work later. On a fast network it should feel close to a local browser. It is a development tool, not a replacement for an everyday browser.

## Solution

Build a Linux Chromium fork that runs headlessly on a remote machine and a Linux desktop client that connects over OpenSSH. The server runs the web engine, owns live browser state, and performs paint and layerization. The split is after layerization and before rasterization: the server sends incremental layer and paint updates with referenced assets, and the client rasterizes and composites them locally. No full-page pixels are streamed. A shared Gallium protocol carries input, browser and session events, and rendering updates.

A **session** is a named browser window on the server: it contains tabs and shares cookies and site storage with other sessions under the same remote Unix account. An **attachment** is one desktop window's connection to one session. An attachment can **control** a tab or **observe** it. Multiple attachments can use the same session and control different tabs. Losing an attachment releases its control, not its tabs. Stopping or restarting the server can lose all live sessions.

## User Stories

1. As a developer, I want to run Gallium's server and desktop client on Linux, so that I can use it on my development machines.
2. As a server operator, I want to install, start, and stop the headless server explicitly, so that the desktop client does not manage server processes for me.
3. As a server operator, I want the server to survive the terminal I started it from, so that closing SSH does not end my browser session.
4. As a developer, I want to enter an SSH destination in the desktop app, so that I can reach my remote browser using my existing SSH setup.
5. As a developer, I want a clear error and start instructions if Gallium is not running remotely, so that I know what to do without guessing.
6. As a developer, I want to list and select sessions on the remote host, so that I can return to a particular set of tabs.
7. As a developer, I want to create and explicitly destroy sessions, so that I can organize and clean up my work.
8. As a developer, I want to open, select, and close tabs within a session, so that I can work with multiple pages.
9. As a developer, I want the session to stay available after I close its last tab, so that I can open another tab without recreating the session.
10. As a developer, I want multiple Gallium windows to attach to the same or different sessions, so that I can arrange my workspace as I need.
11. As a developer, I want closing a desktop window to detach it rather than close remote tabs, so that I can leave work running.
12. As a developer, I want explicitly destroying a session to close its tabs and return attached windows to the picker, so that the result is unambiguous.
13. As a developer, I want all live tabs and page state to survive even after the last client disconnects, so that I can pick up where I left off.
14. As a developer, I want brief network drops to reconnect automatically to my last-viewed tab, so that I don't have to navigate back to my work.
15. As a developer, I want to see the current tab list if my last-viewed tab is gone, so that I can choose another tab.
16. As a developer, I want a clear disconnected or session-gone state after the server stops or restarts, so that I don't mistake a new session for my previous work.
17. As a developer, I want two clients to interact with different tabs in the same session, so that one client's activity doesn't block the other's.
18. As a developer, I want to observe a tab someone is already controlling, so that I don't interrupt them just by opening it.
19. As a developer, I want a new attachment to get control of an unclaimed tab, so that everyday single-client browsing doesn't require a separate takeover step.
20. As a developer, I want to take control of a tab immediately and without approval, so that I can switch between clients when I choose.
21. As a developer, I want held keys, buttons, and gestures cleared on takeover or disconnect, so that a previous controller cannot leave the tab stuck.
22. As a developer, I want a reconnecting window to observe rather than reclaim control, so that it doesn't interrupt another client or replay old input.
23. As an observer, I want my window to scale the controller's view locally, so that resizing my window doesn't relayout their page.
24. As a developer, I want site sign-in and storage shared across my sessions on the same server account, so that opening a session behaves like opening another window in a normal browser.
25. As a developer, I want `localhost:3000` to reach the remote machine, so that I can use a Next.js todo app running there without forwarding its port.
26. As a developer, I want to add, edit, and complete todos and see Fast Refresh after a source edit, so that I can work with a live development server.
27. As a developer, I want to open and scroll a Wikipedia article, so that I can read documentation and reference material.
28. As a developer, I want to open Hacker News and follow the first story link, including a normal new-tab link, so that navigation beyond a landing page works.
29. As a browser user, I want an address bar, back, forward, and reload, so that I can navigate without a terminal.
30. As a browser user, I want mouse and keyboard input, scrolling, text selection, and plain-text clipboard support, so that I can interact with ordinary pages and forms.
31. As a developer, I want the client to draw the page locally without full-page streaming, so that Gallium's responsiveness doesn't depend on shipping a video of the browser.
32. As a developer, I want clicks, typing, and scrolling to feel nearly local on a fast LAN, so that remote development doesn't feel sluggish.
33. As a developer, I want incompatible builds and detectable unsupported rendering to fail clearly, so that I can distinguish them from a broken connection.
34. As a future integrator, I want the desktop shell separate from the browser client, so that another desktop app or a web host can eventually embed Gallium without adopting its window UI.
35. As a future tooling developer, I want session and tab operations expressed semantically in the protocol, so that an agent-oriented CLI can eventually manage them without screen scraping.

## Implementation Decisions

- **Rendering boundary: post-layerization, pre-raster.** The server owns Chromium, web networking, JavaScript, document state, layout, paint, and layerization. Use Chromium’s `cc` compositor commit boundary as the architectural handoff: send incremental layer updates, paint records, relevant transform, clip, effect, and scroll state, and referenced assets before page rasterization. The client caches assets, rasterizes and composites locally, and presents on its own display schedule. Treat the commit as an asynchronous handoff, not a synchronous RPC or a wire format. The exact Chromium hook, wire representation, and raster/compositor integration remain implementation choices. Individual images and video may be sent as media assets; do not substitute server-rasterized page tiles for the client’s rasterization, or build a full-page pixel stream in any form, including fallback or debug paths.
- **Transport and trust boundary.** Use system OpenSSH with its existing host configuration, SSH agent, and host-key verification. Use a non-PTY SSH bridge to reach the already-running server for that remote Unix account. The SSH login is the only account boundary. Gallium does not implement authentication, permissions, invitations, or per-tab access control. Normal website sign-in is separate and is handled by the remote browser.
- **Logical protocol.** Carry input, rendering data, and semantic browser/session commands and events through one logical Gallium protocol, independent of the transport. Do not require all traffic to use one byte stream if visual updates are observed to delay interactive traffic. Version the protocol and fail clearly on incompatible peers; matching client/server builds may be required, and there is no backward-compatibility promise.
- **Explicit server lifecycle.** The server runs headlessly per remote Unix account. Provide explicit start and stop commands; it remains alive after the initiating terminal closes and after the last attachment leaves. The desktop app never auto-installs or auto-starts it. If it is not running, show how to start it. No idle shutdown or recovery of live sessions across server restarts is required.
- **Server authority.** The server owns sessions, tabs, web state, control assignments, and the last-viewed session and tab for a reconnectable attachment. All sessions under one remote Unix account share normal Chromium cookies and site storage, subject to normal web-origin and browser storage rules. The desktop client keeps only the local state it needs to connect, render, and identify an attachment on reconnect. Browsing, including `localhost`, resolves from the server without client-side URL rewriting or forwarding the web app's port.
- **Window and tab lifecycle.** A connected work window shows exactly one session and one selected tab at a time. Multiple windows can attach to the same or different sessions independently. Close-window detaches; close-tab changes the session and may leave it empty; destroy-session closes its tabs and returns its attached windows to the picker. Ordinary link-driven new tabs belong to the same session.
- **Input arbitration.** Enforce at most one controller per tab on the server, independently across tabs. A fresh attachment opening an unclaimed tab normally gains control; if the tab is claimed it observes. An explicit takeover takes effect as soon as the server processes it, with no prompt to the previous controller. Stop accepting its input, clear held keys and buttons, and cancel its in-progress gestures. The controller defines the viewport; observers scale locally. On server detection of disconnect, release every tab controlled by that attachment and apply the same input cleanup. Do not transfer control automatically to another observer.
- **Reconnect.** Show offline state while retrying transient disconnects with backoff. Use an opaque reconnect ID to restore the server-side attachment view. Restore the last-viewed tab as an observer even when it is unclaimed. If only the tab is gone, show the session's current tab list. If the session is gone or SSH needs user attention, stop retrying and explain the state. Never buffer input for replay or silently create a replacement session.
- **Client and platform seams.** Ship both sides on Linux, including the development environment. Build the session picker and tab UI as part of the real client from the start; no standalone throwaway spike is required. Separate the reusable client protocol, input, and rendering layer from the Linux desktop shell without promising a public SDK. Isolate platform-specific launch, transport, and windowing integration where practical; keep session operations independent of the UI and suitable for later semantic consumers.

## Testing Decisions

Use the **real desktop client against the real headless server over OpenSSH** as the primary acceptance seam. Test observable outcomes—rendered content, navigation, control ownership, live page state, and error messages—not private Chromium methods or a particular paint encoding. Use the two Linux machines and `adm` for disposable Wayland desktop sessions on the client side. `adm` is test infrastructure, not a runtime dependency. No existing project tests, glossary, or ADRs were available for review in the workspace.

- **Required browsing journeys:** (1) run a Next.js todo app at `localhost:3000` on the server, open it from Gallium, add/edit/complete a todo, and see Fast Refresh after a source edit; (2) open and scroll a Wikipedia article; (3) open Hacker News and click through to the first story. Confirm visible content and ordinary interaction, including link-driven navigation. Use deterministic test pages for repeatable regressions where public site content changes.
- **Window, session, and shared site state:** With multiple desktop windows, exercise creation, selection, last-tab close, detach, and explicit destruction. Use a deterministic site to verify that separate sessions share cookies and site-local storage. Verify a session survives its last client leaving and that reattachment shows the same live page instance, including unsaved in-memory state.
- **Control and reconnect:** In one session, drive two different tabs concurrently from two clients. Observe a claimed tab, resize the observer without changing the controller's viewport, then take over while input is held or a gesture is active. Verify the former controller's input stops. Drop the connection and verify control is released when the server detects the loss. Reconnect and verify the last tab returns in observer mode, no input was replayed, and a removed tab is handled via the current tab list.
- **Server and transport failures:** Verify the client cannot start a missing server, the server survives closure of the launching terminal, and stopping or restarting the server does not open a replacement session. Verify a mismatched build fails clearly. Exercise transient SSH loss separately from a missing session.
- **Latency diagnostics, not acceptance thresholds:** On the real machine pair, measure input-to-visible-response for scrolling, typing (including a JavaScript-driven field), and clicks that change the page. Record the network conditions and report p50/p95 by interaction when collecting measurements. Include typing during a burst of asset or visual updates to expose queueing. Local Chromium and an existing external pixel-remoting tool can provide comparison points; Gallium must not implement pixel remoting for the comparison. The maintainer judges whether it feels local enough on a fast network. There is no numerical pass/fail target.
- **Best-effort compatibility exploration:** Try opening LinkedIn, signing in with Google through the normal flow, and proceeding through Easy Apply as far as the supported features permit. Provider restrictions or an upload requirement may block the flow. Record where it stops; neither completion nor actual job submission is an MVP gate. Do not submit a real application as a smoke test or bypass provider checks.
- Prefer the end-to-end seam above. Add focused tests at the observable client/server protocol boundary only where useful for deterministic control, reconnect, and failure regressions that are hard to reproduce through the desktop.

## Out of Scope

- Full-page pixel or video streaming under any circumstances, including fallback and debugging.
- Gallium authentication, permissions, invitations, or cross-account session sharing.
- Automatic server installation or startup, idle shutdown, or restoration of live sessions after server restart.
- Non-Linux deliverables, non-SSH transports, public SDK or cross-version compatibility guarantees, and shipping desktop or web embeddings.
- The semantic session-management CLI for agents. The explicit server lifecycle commands are in scope.
- General daily-driver compatibility; uploads, downloads, DevTools UI, browser permission prompts, browser extensions, and DRM playback.
- Full LinkedIn/Google/Easy Apply compatibility as a release requirement.

## Further Notes

A disconnect and a restart are intentionally different: a disconnect ends control for one attachment but leaves its live work running; a restart may end that work entirely. Session isolation is a windowing concern, not a site-storage boundary. Keep both distinctions visible in implementation and acceptance tests.

