build_sparchw_input() (
    log "  Building sparchw input support..."

    local build_directory="${WORK}/sparc-input-build"
    rm -rf "${build_directory}" || return 1
    mkdir -p "${build_directory}" || return 1

    cp "${source_directory}/sparc_input.c" "${build_directory}/" || return 1
    cp "${source_directory}/sparc_input.h" "${build_directory}/" || return 1

    cd "${build_directory}" || return 1

    log "  Compiling sparc_input.c (shared)..."
    ${CC} ${COMMON_CFLAGS} ${COMMON_CPPFLAGS} \
        -I"${source_directory}" \
        -fPIC -c sparc_input.c -o sparc_input_shared.o ${COMMON_LIBS} \
        > "${LOGS}/sparc-input-shared-compile.log" 2>&1 \
    || { log "  Compile FAILED:"; tail -20 "${LOGS}/sparc-input-shared-compile.log"; return 1; }

    ${CC} ${COMMON_LDFLAGS} -shared \
        -Wl,-soname,libsparc_input.so.0 \
        -o libsparc_input.so.0.1.0 sparc_input_shared.o ${COMMON_LIBS} \
        > "${LOGS}/sparc-input-shared-link.log" 2>&1 \
    || { log "  Link FAILED:"; tail -20 "${LOGS}/sparc-input-shared-link.log"; return 1; }

    log "  Compiling sparc_input.c (static)..."
    ${CC} ${COMMON_CFLAGS} ${COMMON_CPPFLAGS} \
        -I"${source_directory}" \
        -c sparc_input.c -o sparc_input_static.o \
        > "${LOGS}/sparc-input-static-compile.log" 2>&1 \
    || { log "  Static compile FAILED:"; tail -20 "${LOGS}/sparc-input-static-compile.log"; return 1; }

    ${AR} rcs libsparc_input.a sparc_input_static.o || return 1

    local install_lib="${staging_destination}${PREFIX}/lib"
    local install_include="${staging_destination}${PREFIX}/include"
    mkdir -p "${install_lib}" "${install_include}" || return 1

    cp libsparc_input.so.0.1.0 "${install_lib}/" || return 1
    ln -s libsparc_input.so.0.1.0 "${install_lib}/libsparc_input.so.0" || return 1
    ln -s libsparc_input.so.0.1.0 "${install_lib}/libsparc_input.so" || return 1
    cp libsparc_input.a "${install_lib}/" || return 1
    cp sparc_input.h "${install_include}/" || return 1

    log "  Compiling kbd_reset..."
    cp "${source_directory}/kbd_reset.c" "${build_directory}/" || return 1
    ${CC} ${COMMON_CFLAGS} ${COMMON_CPPFLAGS} ${COMMON_LDFLAGS} \
        -o kbd_reset kbd_reset.c ${COMMON_LIBS} \
        > "${LOGS}/kbd-reset-compile.log" 2>&1 \
    || { log "  kbd_reset compile FAILED:"; tail -20 "${LOGS}/kbd-reset-compile.log"; return 1; }

    local install_bin="${staging_destination}${PREFIX}/bin"
    mkdir -p "${install_bin}" || return 1
    cp kbd_reset "${install_bin}/" || return 1

    log "  Installed libsparc_input.so.0.1.0 + libsparc_input.a + sparc_input.h + kbd_reset"

    cp -P "${install_lib}"/libsparc_input.* "${SYSROOT}${PREFIX}/lib/" 2>/dev/null || true
    cp "${install_include}/sparc_input.h" "${SYSROOT}${PREFIX}/include/" || return 1
)
