# Dreamcast compatibility

POPSurf targets web content from the Dreamcast era. This page describes the
current implementation, not a roadmap.

## Implemented

- HTML and CSS layout through litehtml and Gumbo
- Tables, framesets, frames, image maps, marquees, and blinking text
- GIF animation, JPEG, PNG, and tiled backgrounds
- Links, history, bookmarks, free-pointer navigation, and an on-screen keyboard
- Dreamcast controller, keyboard, and mouse input
- Text, password, checkbox, radio, select, textarea, button, and file controls
- URL-encoded form submission with GET or POST; multipart upload of VMU saves
- HTTP/1.1 and HTTPS, DNS, redirects, chunked responses, keep-alive, and byte
  ranges. HTTPS is TLS 1.2 (BearSSL) and checks the hostname, certificate chain
  and validity dates against the Mozilla CA list, downloaded into RAM the first
  time an https page is opened
- Cookies, with Domain, Path, Expires, Max-Age and Secure, kept on the VMU
- Broadband Adapter, LAN adapter, W5500, and DreamPi over the modem or serial
- MIDI, ADX, and SWF audio
- A SWF 4 player with an ActionScript 1 interpreter
- A Java applet runtime targeting part of the JDK 1.1 API

## Limitations

- No TLS 1.3. Sites that only offer TLS 1.3 can be opened through the optional
  dc99.net helper, which the user turns on from the menu; that leg is plain
  HTTP (see [`dc99/README.md`](../dc99/README.md))
- File controls send VMU saves only
- No JavaScript runtime
- SWF and Java support are compatibility subsets, not complete implementations
- One live page at a time and fixed memory limits suitable for a 16 MB console

## User agent

```text
Mozilla/4.0 (compatible; POPSurf/0.1; DC99; Dreamcast)
```

The `Mozilla/4.0` prefix preserves compatibility with servers that send simpler
markup to unknown browsers. Sites can match `POPSurf` when browser-specific
handling is necessary.
