build_sparchw_audio() (
    log "  Building sparchw audio support..."

    # sparc-audio is currently header-only (all inline/macro).
    # Install the header so downstream packages (SDL2, ScummVM) can use it.
    local install_include="${staging_destination}${PREFIX}/include"
    mkdir -p "${install_include}" || return 1

    cp "${source_directory}/sparc_audio.h" "${install_include}/" || return 1
    log "  Installed sparc_audio.h (header-only library)"

    # Stage into sysroot for downstream
    cp "${install_include}/sparc_audio.h" "${SYSROOT}${PREFIX}/include/" || return 1
)
