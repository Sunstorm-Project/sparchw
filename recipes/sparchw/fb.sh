build_sparchw_fb() (
    log "  Building sparchw fb support..."

    local build_directory="${WORK}/sparc-fb-build"
    rm -rf "${build_directory}" || return 1
    mkdir -p "${build_directory}" || return 1

    # Copy sources to writable build directory
    cp "${source_directory}/sparc_fb.c" "${build_directory}/" || return 1
    cp "${source_directory}/sparc_fb.h" "${build_directory}/" || return 1
    cp "${source_directory}/tcx_mode_client.h" "${build_directory}/" || return 1

    cd "${build_directory}" || return 1

    local x11_include_path="${SYSROOT}/usr/openwin/include"
    local x11_lib_path="${SYSROOT}/usr/openwin/lib"
    local dga_include_path="${source_directory}"

    # Build shared library
    log "  Compiling sparc_fb.c (shared)..."
    ${CC} ${COMMON_CFLAGS} ${COMMON_CPPFLAGS} \
        -I"${x11_include_path}" \
        -I"${dga_include_path}" \
        -fPIC -c sparc_fb.c -o sparc_fb_shared.o \
        > "${LOGS}/sparc-fb-shared-compile.log" 2>&1 \
    || { log "  Compile FAILED:"; tail -20 "${LOGS}/sparc-fb-shared-compile.log"; return 1; }

    # Build a libdga.so stub so ld can emit DT_NEEDED=libdga.so.1 in
    # libsparc_fb.so.1.  The Solaris 7 sysroot ships libX11/libXext but
    # not libdga; Sun's real libdga.so.1 lives at /usr/openwin/lib/ on
    # every Solaris 7 target and resolves the XDga*/dga_win_* symbols
    # at runtime.  Without the DT_NEEDED the previous build used
    # --allow-shlib-undefined, leaving unresolved symbols on the PLT —
    # under lazy binding those poison return paths when lazy resolution
    # fails, manifesting as a libthread SIGSEGV far from the real cause.
    log "  Building libdga.so.1 stub for DT_NEEDED resolution..."
    cat > dga_stubs.c <<'STUB_EOF'
/* Stub implementations — only used at LINK time to resolve DT_NEEDED.
   At runtime, ld.so.1 on the Solaris 7 target binds these symbols to
   the real /usr/openwin/lib/libdga.so.1 before any stub code runs. */
typedef void * Display;
typedef unsigned long XID;
typedef XID Window;
typedef int Dga_token;
typedef void * Dga_window;
Dga_token XDgaGrabWindow(Display *d, Window w) { (void)d; (void)w; return 0; }
int XDgaUnGrabWindow(Display *d, Window w) { (void)d; (void)w; return 0; }
void dga_init_version(int v) { (void)v; }
Dga_window dga_win_grab(int a, Dga_token t) { (void)a; (void)t; return 0; }
int dga_win_ungrab(Dga_window w, int a) { (void)w; (void)a; return 0; }
int dga_win_bbox(Dga_window w, int *a, int *b, int *c, int *d) { (void)w; (void)a; (void)b; (void)c; (void)d; return 0; }
int dga_win_empty(Dga_window w) { (void)w; return 1; }
STUB_EOF
    ${CC} ${COMMON_CFLAGS} -fPIC -c dga_stubs.c -o dga_stubs.o \
        > "${LOGS}/sparc-fb-dga-stub-compile.log" 2>&1 \
    || { log "  DGA stub compile FAILED:"; tail -20 "${LOGS}/sparc-fb-dga-stub-compile.log"; return 1; }
    ${CC} ${COMMON_LDFLAGS} -shared \
        -Wl,-soname,libdga.so.1 \
        -nostdlib \
        -o libdga.so.1 dga_stubs.o \
        > "${LOGS}/sparc-fb-dga-stub-link.log" 2>&1 \
    || { log "  DGA stub link FAILED:"; tail -20 "${LOGS}/sparc-fb-dga-stub-link.log"; return 1; }
    # -ldga searches for libdga.so (unversioned); point it at our stub.
    ln -sf libdga.so.1 libdga.so || return 1

    # Link libsparc_fb against real X11/Xext in the sysroot and the
    # local libdga stub.  DT_NEEDED now correctly lists libX11, libXext,
    # libdga; ld.so.1 auto-loads them at program startup, PLT slots for
    # XDga*/dga_win_* resolve cleanly, no lazy-binding poisoning.
    ${CC} ${COMMON_LDFLAGS} -shared \
        -Wl,-soname,libsparc_fb.so.1 \
        -L"${x11_lib_path}" -L. \
        -o libsparc_fb.so.1.0.0 sparc_fb_shared.o \
        -lX11 -lXext -ldga ${COMMON_LIBS} \
        > "${LOGS}/sparc-fb-shared-link.log" 2>&1 \
    || { log "  Link FAILED:"; tail -20 "${LOGS}/sparc-fb-shared-link.log"; return 1; }

    # Build static library
    log "  Compiling sparc_fb.c (static)..."
    ${CC} ${COMMON_CFLAGS} ${COMMON_CPPFLAGS} \
        -I"${x11_include_path}" \
        -I"${dga_include_path}" \
        -c sparc_fb.c -o sparc_fb_static.o \
        > "${LOGS}/sparc-fb-static-compile.log" 2>&1 \
    || { log "  Static compile FAILED:"; tail -20 "${LOGS}/sparc-fb-static-compile.log"; return 1; }

    ${AR} rcs libsparc_fb.a sparc_fb_static.o || return 1

    # Install
    local install_lib="${staging_destination}${PREFIX}/lib"
    local install_include="${staging_destination}${PREFIX}/include"
    mkdir -p "${install_lib}" "${install_include}" || return 1

    cp libsparc_fb.so.1.0.0 "${install_lib}/" || return 1
    ln -s libsparc_fb.so.1.0.0 "${install_lib}/libsparc_fb.so.1" || return 1
    ln -s libsparc_fb.so.1.0.0 "${install_lib}/libsparc_fb.so" || return 1
    cp libsparc_fb.a "${install_lib}/" || return 1
    cp sparc_fb.h tcx_mode_client.h "${install_include}/" || return 1

    local install_bin="${staging_destination}${PREFIX}/bin"
    mkdir -p "${install_bin}" || return 1

    # Use Solaris libraries from the pristine sysroot. The cross GCC defaults
    # include libsolcompat, which must not be loaded by the setuid guardian.
    log "  Building validated TCX mode guardian..."
    ${CC} --sysroot="${SYSROOT_ORIG:-${SYSROOT}}" -nodefaultlibs -mcpu=v8 -O2 \
        -Wno-incompatible-pointer-types -Wno-implicit-int \
        -Wl,-R,/usr/lib -o "${install_bin}/tcx-mode-run" "${source_directory}/tcx-runtime/tcx-mode-run.c" \
        -lsocket -lnsl -lc -lgcc -lgcc_eh > "${LOGS}/tcx-mode-run-compile.log" 2>&1 \
        || { tail -20 "${LOGS}/tcx-mode-run-compile.log"; return 1; }
    chmod 4755 "${install_bin}/tcx-mode-run" || return 1
    mkdir -p "${staging_destination}${PREFIX}/libexec" || return 1
    install -m 0555 "${source_directory}/tcx-runtime/tcx-console" \
        "${staging_destination}${PREFIX}/libexec/tcx-console" || return 1

    # This library runs in the unprivileged application, after UID drop.
    ${CC} --sysroot="${SYSROOT_ORIG:-${SYSROOT}}" -nodefaultlibs -mcpu=v8 -O2 -fPIC -shared -Wl,-z,defs \
        -Wl,-R,/usr/lib -o "${staging_destination}${PREFIX}/libexec/tcx-opl-client.so" \
        "${source_directory}/tcx-runtime/tcx-opl-client.c" -ldl -lpthread -lsocket -lnsl -lc -lgcc -lgcc_eh \
        > "${LOGS}/tcx-opl-client-compile.log" 2>&1 \
        || { tail -30 "${LOGS}/tcx-opl-client-compile.log"; return 1; }
    chmod 0755 "${staging_destination}${PREFIX}/libexec/tcx-opl-client.so" || return 1

    # The guardian's root-only kernel-memory helper must be part of the
    # same package, rather than an undocumented manual machine install.
    local kernel_sysroot="${SYSROOT_ORIG:-${SYSROOT}}"
    local gcc_internal_inc
    gcc_internal_inc=$(${CC} -print-file-name=include) || return 1
    local kernel_flags="-D_KERNEL -D__EXTENSIONS__ -mcpu=v8 -O2 -std=gnu99 -ffreestanding -fno-builtin"
    kernel_flags="${kernel_flags} -nostdinc -I${gcc_internal_inc} -I${kernel_sysroot}/usr/include"
    kernel_flags="${kernel_flags} -Wno-implicit-int -Wno-incompatible-pointer-types -Wno-int-conversion"
    ${CC} ${kernel_flags} -include "${source_directory}/kernel_abi.h" \
        -c "${source_directory}/sst_fbctl.c" -o sst_fbctl.o \
        > "${LOGS}/sst-fbctl-compile.log" 2>&1 \
        || { tail -30 "${LOGS}/sst-fbctl-compile.log"; return 1; }
    ${LD} -r -o sst_fbctl sst_fbctl.o || return 1
    mkdir -p "${staging_destination}/kernel/drv" || return 1
    install -m 0755 sst_fbctl "${staging_destination}/kernel/drv/sst_fbctl" || return 1
    install -m 0644 "${source_directory}/sst_fbctl.conf" "${staging_destination}/kernel/drv/sst_fbctl.conf" || return 1
    mkdir -p "${staging_destination}/dev" || return 1
    ln -s ../devices/pseudo/sst_fbctl@0:sst_fbctl "${staging_destination}/dev/sst_fbctl" || return 1

    cp "${source_directory}/tcx-runtime/run-tcx-scummvm" "${install_bin}/" || return 1
    chmod 755 "${install_bin}/run-tcx-scummvm" || return 1
    # Retire the unowned per-game copies without breaking existing callers.
    for legacy in scummvm tcx-320x400; do
        mkdir -p "${staging_destination}${PREFIX}/libexec/${legacy}" || return 1
        ln -s ../../bin/tcx-mode-run \
            "${staging_destination}${PREFIX}/libexec/${legacy}/tcx-guardian" || return 1
    done

    # Stage into sysroot for downstream packages (SDL2 etc.)
    cp -P "${install_lib}"/libsparc_fb.* "${SYSROOT}${PREFIX}/lib/" 2>/dev/null || true
    cp "${install_include}/sparc_fb.h" "${install_include}/tcx_mode_client.h" \
        "${SYSROOT}${PREFIX}/include/" || return 1
    # (libdga.so.1 stub is installed into the sysroot by libx11compat at
    # sysroot-prep time — see libs/libx11compat/Makefile:install-headers.
    # Cross-linking downstream packages resolve libsparc_fb.so.1's
    # DT_NEEDED=libdga.so.1 against that sysroot-resident stub. At target
    # runtime, ld.so.1 finds Sun's real libdga.so.1 at /usr/openwin/lib/.)
)
