TCX fullscreen sessions on Solaris 7

Log in at the physical SPARC console and close Xsun. Start ScummVM with
scummvm, or run another framebuffer application under the guardian:

    /opt/sst/bin/tcx-mode-run -- program [arguments]

SSTspfb installs the guardian and the sst_fbctl kernel helper. The guardian
checks console ownership, saves the display state, and runs the application
as the caller. Games can request a supported resolution without a password.
Only one session can own the display at a time.

Small games use a 320x480 canvas. The other supported modes are 640x480,
800x600, 1024x768, and the stock 1152x900. The guardian checks the measured
scan rate when switching modes and restores the pixels, palette, and timing
when the application exits or crashes.

Keep the guardian running until the game exits. If the guardian itself was
killed, check for a live session before removing a stale display lock.
Set SST_TCX_DEBUG=1 to log mode and restoration details for troubleshooting.
See docs/sparc-drivers.md at the repository root for device permissions
and package installation details.
