# Optional LayeredFS add-on provider

This is the unchanged GPL-2.0-only kaiHEN service module from
[nx2-flow v0.8.0](https://github.com/Olmectron/nx2-flow/blob/v0.8.0/menu/standin.nso).
The upstream project identifies [kaiHEN standin](https://github.com/Olmectron/kaihen/tree/nx2-usb-romfs-autoloader-20261208.1/standin)
as its source. See [LICENSE](../LICENSE). SHA-256 of the supplied module
is `006660786f9a2a27a4bc0038049f48844237069772047710cbb9e3d14c11139f`.

BreRun uses this provider for supported local 64-bit Switch 1 and native
Switch 2 LayeredFS sessions with Service stand-in and prepared add-ons.
External paths and Switch 1 launches over the game’s own copy are excluded. The original two modules remain available for
sessions without this content. The package and runtime both verify the
provider before use. The session data is populated in a temporary copy.
