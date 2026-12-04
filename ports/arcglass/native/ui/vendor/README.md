# Image decoder input for the native UI port

`stb_image.h` is upstream stb_image v2.30, retained with its embedded
MIT/public-domain licensing text.

- Upstream: <https://github.com/nothings/stb>
- Revision: `f0569113c93ad095470c54bf34a17b36646bbbb5`
- Source: <https://raw.githubusercontent.com/nothings/stb/f0569113c93ad095470c54bf34a17b36646bbbb5/stb_image.h>
- SHA-256: `594c2fe35d49488b4382dbfaec8f98366defca819d916ac95becf3e75f4200b3`

This header is preparation for decoding the launcher's local PNG/JPEG
assets without guessing the TV's vendor image-library ABI. It is not yet
integrated into the renderer or installed on the TV.
