# Mesa with Terakan, as FreeBSD-X keeps it

This is not FreeBSD-X's own code. It is a copy of Mesa with **Terakan**, a
Vulkan driver in the making for AMD's Radeon HD 5000 and 6000 cards, kept
here so that the version FreeBSD-X's Radeon kernel driver was tried with can
always be had again, and so that what FreeBSD-X changed in it can be seen.

- **From:** <https://gitlab.freedesktop.org/Triang3l/mesa>, branch `Terakan`,
  commit `34540c293c147354e9f08647c15c6aa89822ae24` of 2026-12-21.
- **By:** Vitaliy "Triang3l" Kuzmin (Terakan) and Mesa's authors. Thank you.
  Questions about Terakan itself belong there, not here.
- **Licence:** Mesa's own, mostly MIT; see `docs/license.rst` and `licenses/`.
  FreeBSD-X's own here (MIT): the `freebsd-x/` folder, this file, and
  `include/drm-uapi/dma-buf.h`. The files Mesa carries under the GPL are
  taken out (see "Files left out" below).
- **History:** this copy starts at that commit, to stay small. The first
  commit is the author's tree, nothing in it changed but 29 files left out
  (below); every later one is FreeBSD-X's and says what it changes and why. `git log` is the list.

## State

Experimental. **Not built with FreeBSD-X, not in its package, not installed.**
It is used only by the try scripts for the iMac's Radeon HD 6770M, together
with the kernel driver `xdrm_radeon` (repo `kernel/xdrm`), whose 3D part is
off unless a try asks for it.

What was seen with it on that card (December 2026):

- The desktop's compositor, shell and seven apps draw on the card, and their
  pictures are right.
- It is Vulkan 1.0. Several samples a pixel are offered, but they are not
  brought together at the end of a pass yet (`terakan_vk_render_pass.c`: "TODO:
  Resolve the attachments"), so FreeBSD-X's 2D canvas (x2d), which needs that,
  tries the card, sees a wrong picture, and lets the processor draw.
- A frame of the desktop takes the card 15 to 17 ms, far more than it should:
  being looked into on the kernel driver's side (the card's clocks).
- Each program's start has the card read a page of a buffer that was let go
  before; the kernel driver's page table turns the read away. Not explained yet.

## Build

    sh freebsd-x/build.sh

Only Terakan is built. The radeon firmware is not here: it comes from
FreeBSD's packages.

## What FreeBSD-X changed

1. `terakan: a log message from the stack isn't freed`: a crash in the
   driver's own error message. Not sent to the author yet.
2. The files that name the GPL taken out, and `dma-buf.h` written anew.

## Taking a newer Terakan

Fetch the author's branch, lay its tree over this one as one commit that names
the new commit, then see that each of FreeBSD-X's changes is still needed and
still applies. Build, and run the tries on the card, before anything depends
on it.

## Files left out

FreeBSD-X keeps nothing under the GPL. Mesa carries, for drivers FreeBSD-X
doesn't build, 27 files that name it: VMware's svga headers ("GPL-2.0 OR
MIT"), Linux's own interface headers for other chips (GPL with Linux's note
for programs that only call the kernel), and tables for other vendors' chips.
None was in `src/amd/terascale`. They are **taken out** of this copy, with the
two GPL texts in `licenses/`:

    src/gallium/drivers/svga/include/      14 headers
    src/etnaviv/hwdb/*/gc_feature_database.h  5
    src/freedreno/vulkan/msm_kgsl.h
    include/drm-uapi/  sync_file.h d3dkmthk.h rknpu_ioctl.h pvr_drm.h
                       lima_drm.h etnaviv_drm.h dma-buf.h

So the drivers they belong to (svga, etnaviv, freedreno, and others' kernel
interfaces) **can't be built from this copy**: it is for Terakan. One of them,
`include/drm-uapi/dma-buf.h`, Terakan's build does use (Mesa's window-system
code): in its place is a short header of FreeBSD-X's own (MIT), written anew,
that names the same three calls of the kernel.

When a newer Terakan is taken, this has to be done again: look for the files
that name the GPL, take them out, and see that Terakan still builds.
