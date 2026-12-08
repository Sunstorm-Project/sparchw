# TCX: read-only physical survey and experimental switch core

Status: physical read-only survey completed; see native-survey-20261028/RESULTS.txt. Runtime timing and FS-slot changes have been physically verified and restored; visible mode switching is still invalid (persistent corruption). Target is **skywarp**, `10.0.0.121`, SunOS 5.7 `Generic_106541-42`, sun4m SPARCstation 4, 160 MB RAM. A QEMU guest is not a substitute for this hardware measurement.

## Scope and current decision

Keep the stock PROM for now. The ROM contains software-controlled timing and clock-slot selection, and the reviewed Solaris driver exposes mapping paths to those blocks. No verified observation establishes that a replacement PROM is required. A usable visible mode still requires scanout/pixel-layout validation. Physical timing and clock selection tests are recorded in the survey results; neither those nor simulated tests establish correct visible output.

The immediate survey changes no clock, timing, graphics ownership, audio, networking, storage, module state, or game state. Do not reboot, start/stop Xsun or ScummVM, modify private game libraries, configuration or saves, or access control-plane mmap offset `0x7000E000`.

## Correction to the earlier read-only tool

Do **not** use the earlier `tcx_read_state.c` `/dev/fb` mmap survey for this stricter procedure. In the saved stock-driver disassembly, `tcx_open` at `0xE20` sets a control bit at THC+`0x818`; `tcx_close` at `0xE8C` invokes `tcx_reset_reg` and control-plane cleanup. Opening and closing the framebuffer is therefore not a guarantee of unchanged hardware state, even with `O_RDONLY` and a read-only mapping.

The new `tcx_readonly.c` opens only the already-existing `sst_fbctl` pseudo-device. Its audited open/close functions check privilege and return; they do not access TCX registers. The utility permits only:

- `SST_TCX_TCX_DRV_KVA`, command `('K' << 8) | 6`, for register set **9**. This obtains the stock driver's existing KVA; it does not call the map ioctl.
- `SST_FBCTL_READ32`, command `('K' << 8) | 1`, at a fixed whitelist of 14 offsets within that block.

The whitelist is `0`, `0x40`, `0x80`, `0x9C`, `0xA0`, `0xA4`, `0xA8`, `0xAC`, `0xB0`, `0xC0`, `0xC4`, `0xC8`, `0xCC`, `0x818`. All lie within the ROM-declared `0x81C`-byte register-set size. There is no arbitrary address/offset argument, mmap call, map ioctl, write ioctl, module-loader call, clock-port access, or framebuffer open.

This depends on the **loaded** `sst_fbctl` implementation matching the reviewed source/ABI. Its raw reads run in kernel context; a wrong module ABI or invalid KVA could still cause a kernel fault. Establish provenance before execution; do not interpret a read failure as permission to scan other regions.

## Stage 1: inventory, without opening graphics devices

An authorized local session may use the established helper from the workspace:

```sh
python3 work/hq-audio/sparc_remote.py 'hostname; uname -a; date' 60
```

The blocked session must not repeat denied network/escalation attempts or switch mechanisms to bypass its execution policy. A separate working session has already verified the identity above.

For the longer inventory, upload `preflight-readonly.sh` with the established FTP tooling and its existing credential handling, then use a short helper command such as:

```sh
python3 work/hq-audio/sparc_remote.py 'sh /tmp/tcx-preflight-readonly.sh' 60
```

The upload destination must match that command. The script reports identity, relevant processes, loaded TCX/sst_fbctl modules, existing device nodes, module-file checksums, and device-tree properties. It does not load anything or open `/dev/fb`.

Review the captured output before proceeding:

1. Confirm the physical identity and kernel revision.
2. Confirm `sst_fbctl` is **already loaded**, and the existing canonical character node `/devices/pseudo/sst_fbctl@0:sst_fbctl` exists. If either is absent, **stop**. Do not modload, add a driver, create a symlink, or fall back to `/dev/fb` in this procedure.
3. Establish that the loaded module corresponds to the reviewed ABI. A filesystem checksum identifies a file; it alone does not prove that exact file is what was loaded previously. If provenance is uncertain, stop and resolve it separately.
4. Verify the `SUNW,tcx` device's actual reg property and retain its full output. Reg9 is expected at SBus offset `0x300000`, size `0x81C`; mismatch means stop and revisit the address model.
5. Record Xsun/game status. Do not stop them to make this survey work. If graphics state is changing, defer the snapshot rather than altering shared activity.

## Stage 2: build and capture through existing mapping only

Build with the established Solaris 7 SPARC toolchain in an authorized build environment. The source uses C89 and standard Solaris interfaces:

```sh
cc -O2 -o tcx_readonly tcx_readonly.c
./tcx_readonly --selftest
```

On the host, the offline test script also checks the switch core:

```sh
sh test-host.sh
```

Transfer the **SPARC** executable to a dedicated temporary path using established FTP tooling. No host executable should be mislabeled or installed as a SPARC binary. No system or private game library replacement is required.

After the Stage 1 conditions are satisfied, the physical command is:

```sh
/tmp/tcx_readonly --read-existing
```

Or through the existing helper:

```sh
python3 work/hq-audio/sparc_remote.py '/tmp/tcx_readonly --read-existing' 60
```

The utility captures the fixed register whitelist, takes 16 raw line-counter samples, and rechecks the nine timing words. It stops on failure; it never makes a replacement mapping. Per-ioctl sampling may be slow, so **no refresh or pixel-clock frequency is inferred from these samples**. If the counter appears stationary, this is an observation to investigate, not proof of a clock lock.

## Interpretation and the ROM-versus-driver decision

| Observation | What it establishes |
|---|---|
| Existing reg9 snapshot matches a ROM preset | Establishes timing state; does not establish active FS pins, PLL table contents, or write access. |
| Read interface missing or fails | Survey is blocked; does not establish a hardware lock or a need to replace PROM. |
| A separately coordinated correct-port test changes scan timing and restores it | Positive evidence for the driver/software path with the stock PROM. |
| A correctly verified write has no effect | Requires access-width, mapping, bus and hardware-state investigation before blaming PROM. |
| A real post-boot gate is identified | Determine whether a driver can reopen it, or a boot-time RAM/NVRAM patch can avoid it, before considering ROM replacement. |
| Clock is electrically fixed or the output cannot support the requested signal | Hacked PROM is not automatically a remedy. |

A write experiment is **not authorized by this read-only procedure**. Coordinate before changing shared graphics. The application, stock driver's cached geometry, console and X state must be handled together for a finished runtime mode switch.

## Experimental core and validation

`tcx_switch.c/.h` is an isolated, callback-based implementation of the decoded ROM timing/FS sequence and captured-state restoration. It is not linked into the production framebuffer library, installed, or automatically executed. It refuses an unverified original FS or out-of-range timing fields. It does not reset the controller, touch strapping or linecount, program PLL N/divider values, or clear VRAM.

Host tests exercise 18 ROM mode tuples with explicit restoration and inject failure at each of the 12 forward register writes. The read-only utility's fake transport tests verify all 14 permitted offsets and reject clock/control-plane/cursor offsets before issuing a request. These are offline tests, not physical-hardware evidence.

No socket, Docker, remote command, graphics change or reboot is performed by `test-host.sh`. Host compilation does not prove target compilation or installed-module compatibility.
