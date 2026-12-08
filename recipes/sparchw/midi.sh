BPPMIDI_REPO="https://github.com/Sunstorm-Project/bppmidi.git"
# PINNED: freezing at a specific commit avoids a silent cache trap
# where the package fingerprint (hashed from packages/sparc-midi/)
# stays identical while the bppmidi branch HEAD moves under us.
# Bump by editing this line; the package fingerprint then changes
# and downstream consumers correctly rebuild.
BPPMIDI_REF="c1ceb1ce051dfeaf93e15afedf98e0670ded6dbd"

build_sparchw_midi() (
    log "  Building sparchw midi support..."

    local build_directory="${WORK}/sparc-midi-build"
    rm -rf "${build_directory}" || return 1
    mkdir -p "${build_directory}" || return 1

    # Clone bppmidi repo at the pinned commit.  git clone can't combine
    # --depth 1 with an arbitrary commit sha, so we init-then-fetch.
    log "  Cloning bppmidi repo at ${BPPMIDI_REF}..."
    local bppmidi_source="${build_directory}/bppmidi-src"
    rm -rf "${bppmidi_source}" || return 1
    mkdir -p "${bppmidi_source}" || return 1
    (
        cd "${bppmidi_source}" || return 1
        git init -q
        git remote add origin "${BPPMIDI_REPO}"
        git fetch --depth 1 origin "${BPPMIDI_REF}"
        git checkout -q FETCH_HEAD
    ) > "${LOGS}/sparc-midi-clone.log" 2>&1 \
    || { log "  bppmidi clone FAILED:"; tail -20 "${LOGS}/sparc-midi-clone.log"; return 1; }

    # ────────────────────────────────────────────────────────────────
    # Kernel module (bppmidi.ko)
    # ────────────────────────────────────────────────────────────────
    log "  Cross-compiling bppmidi kernel module..."
    # -D__EXTENSIONS__: Solaris 7 <sys/signal.h> gates the k_sigset_t typedef
    # and <sys/siginfo.h> include behind __EXTENSIONS__ / _POSIX_C_SOURCE /
    # _XOPEN_SOURCE / (__STDC__-0==0). Under -std=gnu89 __STDC__==1, so without
    # __EXTENSIONS__ the typedefs vanish while the _KERNEL-only block still
    # references them — every kernel-mode compile of a DDI driver needs this.
    local kernel_flags="-D_KERNEL -D__EXTENSIONS__ -DSVR4 -DSOL2 -DSUNOS -DSPARC"
    kernel_flags="${kernel_flags} -mcpu=v8 -O2 -ffreestanding -fno-builtin"
    kernel_flags="${kernel_flags} -std=gnu89 -w"
    # -nostdinc: kernel code must not see userland headers (libsolcompat
    # sysroot-patched headers or GCC's include-fixed/ copies).
    # We add back only the raw Solaris 7 kernel/DDI headers from the
    # sysroot's /usr/include, plus GCC's own internal headers (stdarg.h
    # etc.) which are needed even in freestanding mode.
    #
    # Use the pristine pre-overlay sysroot (SYSROOT_ORIG) for kernel
    # headers — the libsolcompat overlay extends sys/auxv.h with
    # <stdint.h>, whose int8_t typedef ('signed char') conflicts with
    # Solaris's sys/int_types.h ('char') under -D_KERNEL.  Kernel code
    # doesn't use any libsolcompat stubs anyway.
    local gcc_internal_inc
    gcc_internal_inc=$(${CC} -print-file-name=include) || return 1
    local kernel_sysroot="${SYSROOT_ORIG:-${SYSROOT}}"
    kernel_flags="${kernel_flags} -nostdinc -I${gcc_internal_inc} -I${kernel_sysroot}/usr/include"
    # The pre-overlay sysroot's <sys/inttypes.h> declines to typedef
    # int64_t/uint64_t under -std=gnu89 (see /usr/include/sys/int_types.h
    # gating macros), but Solaris 7's <sys/sunddi.h> uses uint64_t in
    # function prototypes.  Inject minimal typedefs so the kernel build
    # sees them.  Don't pull in stdint.h here (conflicts with
    # sys/int_types.h's int8_t typedef under _KERNEL).
    local k_prelude="${build_directory}/k_prelude.h"
    cat > "${k_prelude}" << 'PRELUDE_EOF'
#ifndef _SST_K_PRELUDE_H
#define _SST_K_PRELUDE_H
typedef long long          int64_t;
typedef unsigned long long uint64_t;
#endif
PRELUDE_EOF
    # bppmidi.c forward-declares minclsyspri itself so we don't have to
    # -include sys/disp.h here — that header transitively pulls
    # sys/auxv.h, which the libsolcompat sysroot overlay extends with
    # stdint.h; that conflicts with sys/int_types.h's int8_t typedef
    # under -D_KERNEL ('signed char' vs 'char').

    ${CC} ${kernel_flags} -include "${k_prelude}" \
        -I"${bppmidi_source}" \
        -c "${bppmidi_source}/bppmidi.c" \
        -o "${build_directory}/bppmidi.o" \
        > "${LOGS}/sparc-midi-kernel-compile.log" 2>&1 \
    || { log "  kernel compile FAILED:"; tail -30 "${LOGS}/sparc-midi-kernel-compile.log"; return 1; }

    ${LD} -r -o "${build_directory}/bppmidi" "${build_directory}/bppmidi.o" \
        > "${LOGS}/sparc-midi-kernel-link.log" 2>&1 \
    || { log "  kernel link FAILED:"; tail -20 "${LOGS}/sparc-midi-kernel-link.log"; return 1; }

    log "  Built kernel module: $(file "${build_directory}/bppmidi" | sed 's/.*ELF/ELF/')"

    # ────────────────────────────────────────────────────────────────
    # Userland library (libsparc_midi.so + .a)
    # ────────────────────────────────────────────────────────────────
    log "  Compiling libsparc_midi (shared)..."
    cp "${source_directory}/sparc_midi.c" "${build_directory}/" || return 1
    cp "${source_directory}/sparc_midi.h" "${build_directory}/" || return 1

    cd "${build_directory}" || return 1
    ${CC} ${COMMON_CFLAGS} ${COMMON_CPPFLAGS} \
        -fPIC -c sparc_midi.c -o sparc_midi_shared.o \
        > "${LOGS}/sparc-midi-shared-compile.log" 2>&1 \
    || { log "  shared compile FAILED:"; tail -20 "${LOGS}/sparc-midi-shared-compile.log"; return 1; }

    ${CC} ${COMMON_LDFLAGS} -shared \
        -Wl,-soname,libsparc_midi.so.1 \
        -o libsparc_midi.so.1.0.0 sparc_midi_shared.o \
        > "${LOGS}/sparc-midi-shared-link.log" 2>&1 \
    || { log "  shared link FAILED:"; tail -20 "${LOGS}/sparc-midi-shared-link.log"; return 1; }

    log "  Compiling libsparc_midi (static)..."
    ${CC} ${COMMON_CFLAGS} ${COMMON_CPPFLAGS} \
        -c sparc_midi.c -o sparc_midi_static.o \
        > "${LOGS}/sparc-midi-static-compile.log" 2>&1 \
    || { log "  static compile FAILED:"; tail -20 "${LOGS}/sparc-midi-static-compile.log"; return 1; }

    ${AR} rcs libsparc_midi.a sparc_midi_static.o || return 1

    # ────────────────────────────────────────────────────────────────
    # Install everything
    # ────────────────────────────────────────────────────────────────
    local install_lib="${staging_destination}${PREFIX}/lib"
    local install_include="${staging_destination}${PREFIX}/include"
    local install_drv="${staging_destination}/kernel/drv"
    mkdir -p "${install_lib}" "${install_include}" "${install_drv}" || return 1

    # Userland library
    cp libsparc_midi.so.1.0.0 "${install_lib}/" || return 1
    ln -s libsparc_midi.so.1.0.0 "${install_lib}/libsparc_midi.so.1" || return 1
    ln -s libsparc_midi.so.1.0.0 "${install_lib}/libsparc_midi.so" || return 1
    cp libsparc_midi.a "${install_lib}/" || return 1
    cp sparc_midi.h "${install_include}/" || return 1

    # OSS sys/soundcard.h shim — defines SEQ_MIDIPUTC + friends so
    # apps written against OSS (scummvm's seq music driver, timidity,
    # playmidi, midish, ...) compile.  The kernel driver's
    # /dev/sequencer node unwraps the resulting 4-byte packets.
    local install_sys_include="${install_include}/sys"
    mkdir -p "${install_sys_include}" || return 1
    cp "${source_directory}/soundcard.h" "${install_sys_include}/soundcard.h" || return 1

    # Kernel driver/config are owned by the package at their final paths.
    cp "${build_directory}/bppmidi" "${install_drv}/bppmidi" || return 1
    cp "${bppmidi_source}/bppmidi.conf" "${install_drv}/bppmidi.conf" || return 1
    chmod 0755 "${install_drv}/bppmidi" || return 1
    chmod 0644 "${install_drv}/bppmidi.conf" || return 1
    # Own compatibility paths used by earlier installations/tools; keep one
    # canonical driver payload instead of untracked postinstall copies.
    mkdir -p "${staging_destination}${PREFIX}/lib/drv" \
        "${staging_destination}/usr/kernel/drv" || return 1
    for legacy_dir in "${staging_destination}${PREFIX}/lib/drv" \
        "${staging_destination}/usr/kernel/drv"; do
        ln -s /kernel/drv/bppmidi "${legacy_dir}/bppmidi" || return 1
        ln -s /kernel/drv/bppmidi.conf "${legacy_dir}/bppmidi.conf" || return 1
    done


    log "  Installed libsparc_midi.so.1.0.0 + libsparc_midi.a + sparc_midi.h"
    log "  Installed sys/soundcard.h shim (OSS SEQ_* opcodes)"
    log "  Staged kernel driver at ${install_drv}/bppmidi"

    # Stage library + headers into sysroot for downstream packages
    cp -P "${install_lib}"/libsparc_midi.* "${SYSROOT}${PREFIX}/lib/" 2>/dev/null || true
    cp "${install_include}/sparc_midi.h" "${SYSROOT}${PREFIX}/include/" || return 1
    mkdir -p "${SYSROOT}${PREFIX}/include/sys" || return 1
    cp "${install_sys_include}/soundcard.h" "${SYSROOT}${PREFIX}/include/sys/" || return 1
)
