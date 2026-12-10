# Sunstorm repository instructions

Before editing, open and follow `../sunstorm-engineering/AGENTS.md` (relative to this file's directory). If the sibling checkout is absent, read AGENTS.md on the default branch of the [shared engineering repo](https://github.com/Sunstorm-Project/sunstorm-engineering). If both are unavailable, report the missing rules before changing build, installer trust or release behavior.

For changes to the driver or its userland interface, trace the shipped package through the pipeline's `cross-build-userland/packages/sparc-midi/` recipe. Install the resulting package and exercise an existing client through `/dev/midi0`. For registration or device-link changes, check binding and link resolution after installation and check cleanup after removal. Record the SPARC model, device binding, and observed result for hardware tests. Identify legacy socket-based tool results separately from tests of the packaged driver.
