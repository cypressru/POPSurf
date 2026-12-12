# KallistiOS patches

POPSurf runs on stock KallistiOS, but these fixes make networking dependable,
the modem in particular. All are against KOS
`7d0972e32d2d9e7af8d90f52bf0eb5a4dec1bfd7`. Apply them in order, then rebuild
the kernel and libppp:

    cd $KOS_BASE
    git apply /path/to/POPSurf/dc99/kos-patches/01-kos-net-modem-fixes.patch
    git apply /path/to/POPSurf/dc99/kos-patches/02-modem-rxbuf.patch
    git apply /path/to/POPSurf/dc99/kos-patches/03-ppp-yield.patch
    (cd kernel/net && patch net_tcp.c < /path/to/POPSurf/dc99/kos-patches/04-net_tcp_time_wait.patch)
    make -C $KOS_BASE && make -C $KOS_BASE/addons/libppp

Patches 01 to 03 come from WoWDC (`third_party/kos`). The TCP timer and modem
DSP fixes were found on real hardware (BBA over the internet, and a DreamPi).
02 and 03 were tested end to end in Flycast's modem emulation, not yet on
hardware. Each is a separate change:

## 01-kos-net-modem-fixes.patch

- **TCP retransmission timer.** `tcp_send_data()` restarted the timer on every
  send, so while a program kept sending, a lost segment was never sent again.
  It now starts when nothing is in flight and restarts on a retransmission or
  an ACK of new data (RFC 6298).
- **TCP window updates.** `snd.wl1`/`snd.wl2` are set from the SYN-ACK; window
  updates were ignored for a peer whose initial sequence number was in the
  upper half of the sequence space.
- **poll() wakeups** after `tcp_sem` is released (upstream `d458073c`).
- **BBA:** when the TX G2 DMA is refused, the frame goes out by PIO instead of
  a stale TX buffer being sent.
- **Modem DSP handshake.** `dspRead8`/`dspWrite*` waited on MEACC with no
  timeout, and `dspRead16` runs from the modem interrupt, so a stalled DSP
  froze the whole console minutes into a DreamPi session. They wait at most
  2 ms now.
- **Keyboard attach** (upstream PR #1555) and the **iso9660 deadlock** fix
  (upstream PR #1534).

## 02-modem-rxbuf.patch

The modem receive ring grows from 1 KB to 8 KB, and a FIFO overrun no longer
throws away the data already queued. A full ring drops only the new bytes.
A browser is mostly downloading, which is where 1 KB overran.

## 03-ppp-yield.patch

libppp's transmit no longer takes the PPP state lock. It held that lock while
clocking a frame out, which starved receive. It also deadlocked against the
TCP socket mutex: the PPP thread delivers a segment while holding the state
lock, and a sender holds the socket lock while waiting for the state lock. A
transfer in both directions, like a VMU upload while a page loads, could stall
for good. Transmit yields when the modem buffer is full, and the PPP thread
sleeps until the modem receive interrupt wakes it.

## 04-net_tcp_time_wait.patch

A TCP socket whose descriptor is already closed gives back its receive and
send buffers (128 KB) as soon as it enters TIME-WAIT, instead of 30 seconds
later when the socket is removed. Nothing is sent or received in TIME-WAIT
(KOS only copies data in in ESTABLISHED and the FIN-WAIT states, and there it
only re-ACKs), so the buffers are never used again.

Without it, a page with 30 pictures (30 connections) held about 4 MB of dead
buffers and POPSurf ran out of memory after roughly 25 pages. With it, memory
stayed flat over a 120-page test.
