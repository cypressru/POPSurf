# DC99 edition

The DC99 additions to POPSurf. They come from the
[DC99](https://dc99.net) project, which shares its network code with this
browser.

| File | What it does |
|---|---|
| `net99.c` | Connects: BBA, LAN adapter, W5500, or a DreamPi by modem or serial. It is shared with the DC99 app. `dc99_net.c` includes it with `DC99_NET_LINK_ONLY`, which leaves out the app's settings screen and its dc99.net feed client. |
| `dc99_net.c` | The browser's side of `net99.c`: connect, resolve, and modem drop detection. |
| `dc99_cookies.c` | The cookie jar. It is saved to the VMU as `POPSURFCOOKS`. |
| `dc99_vmu.c`, `dc99_upload.c` | VMU save downloads (`.VMI`/`.VMS`/`.DCI`), and uploads through file controls (including Dream Passport's VMFILE format). |
| `dc99_handoff.c` | Lets a menu or patched game start POPSurf on a page, and be returned to. |
| `online-web.php` | The optional HTTPS helper, run on dc99.net. |
| `kos-patches/` | KallistiOS fixes, see its [README](kos-patches/README.md). |

## Things users should know

**The HTTPS helper is not end-to-end encryption.** POPSurf opens https pages
with its own TLS 1.2. For sites that do not work with that (TLS 1.3-only
servers, chains BearSSL cannot verify), the user can turn on the helper from
the menu. The Dreamcast then sends the request to `dc99.net` in plain HTTP,
and dc99.net makes the https request. The page, the site's cookies and form
data, passwords included, can be read on that leg and are handled by the
dc99.net server. The helper is off at every start. Turning it on goes through
a page that explains this, and pages it brought in show **VIA DC99** in the
address bar instead of **HTTPS**. The server keeps no log. It limits each
client address to 120 requests a minute (`DC99_WEB_RATE`), so it cannot be
used as a free open proxy. It also refuses private and reserved addresses.

**DNS.** A network that gives no DNS server gets DCNet's (`46.101.91.123`).
When the network's own server does not answer after three tries, the lookup
falls back to Cloudflare (`1.1.1.1`) and then Google (`8.8.8.8`), and the
first one that answers is kept for the session. Those services then see the
names being looked up.

**Cookies on the VMU.** Sign-ins survive a power-off because the cookies,
session tokens included, are written to the VMU in plain text. Anyone with the
VMU can read them. "Forget sign-ins" in the menu deletes them all. Cookies
whose `Domain` names a whole registry (`com`, `co.uk`, `github.io`, and the
like) are refused.

**Modem.** A dropped line is noticed when a page fails, and the connect page
offers to dial again. A DreamPi that gives no dial tone is dialled blind.

## Configuration

| Define | Default | |
|---|---|---|
| `DC99_TUNNEL_HOST`, `DC99_TUNNEL_PORT` | `dc99.net`, 80 | Where the HTTPS helper is |
| `PS_DISC_DIR` | `/cd/WEB` | POPSurf's folder when it shares a disc with other programs |

Pass these through `DC99_DEFS`, e.g. `make DC99_DEFS=-DDC99_TUNNEL_HOST=\"example.net\"`.
