# KallistiOS patch

`net_tcp_time_wait.patch` changes `kernel/net/net_tcp.c` so that a TCP socket
whose descriptor is already closed gives back its receive and send buffers
(128 KB) as soon as it enters TIME-WAIT, instead of 30 seconds later when the
socket is finally removed. Nothing is sent or received in TIME-WAIT, so the
buffers are never used again.

Without it, a page with 30 pictures (30 connections) held about 4 MB of dead
buffers and POPSurf ran out of memory after roughly 25 pages. With it, memory
stayed flat over a 120-page test.

Apply it inside your KallistiOS tree and rebuild the kernel:

    cd $KOS_BASE/kernel/net && patch net_tcp.c < net_tcp_time_wait.patch && make -C $KOS_BASE/kernel
