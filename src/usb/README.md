The read-only USB mass-storage and FAT/exFAT reader is adapted from Olmectron/nx2-flow v0.7.3 (182d33f), menu/source/usb.
usbms.c, usbms_hs.c and their headers are GPL-2.0-or-later. The FatFs R0.16 sources are by ChaN under the terms in fatfs/LICENSE.txt.
BreRun uses one session with up to four 4 KiB transfers per read command.
For large fragmented exFAT files, the read-only adapter indexes physical runs on the first bulk or distant read. The index is capped at 256 KiB and released on close, file change or error. Small header probes, contiguous exFAT files and writable preparation mounts use ordinary FatFs reads.
Switch 1 Direct uses its own read-only USB runtime. Its existing file map also covers fragmented exFAT. Both readers bound the FatFs link-map walk by the declared file length and reject cyclic or truncated chains.
