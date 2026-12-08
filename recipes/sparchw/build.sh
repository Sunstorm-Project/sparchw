PKG_CODE="SSTsphw"
VERSION="1.0.0"
URL=""
SHA256=""

build_sparchw() {
    banner "Building: sparchw ${VERSION}"
    local recipe_path="${BASH_SOURCE[0]}"
    if [ -L "${recipe_path}" ]; then
        local recipe_link
        recipe_link=$(readlink "${recipe_path}") || return 1
        recipe_path="$(dirname -- "${recipe_path}")/${recipe_link}"
    fi
    local recipe_directory
    recipe_directory=$(CDPATH= cd -- "$(dirname -- "${recipe_path}")" && pwd) || return 1
    local source_directory="${recipe_directory}/../.."
    local staging_destination="${STAGING}/sparchw"
    rm -rf "${staging_destination}" || return 1

    source "${recipe_directory}/input.sh" || return 1
    source "${recipe_directory}/fb.sh" || return 1
    source "${recipe_directory}/audio.sh" || return 1
    source "${recipe_directory}/midi.sh" || return 1

    build_sparchw_input || return 1
    build_sparchw_fb || return 1
    build_sparchw_audio || return 1
    build_sparchw_midi || return 1

    find "${staging_destination}" -type d -exec chmod 0755 {} + || return 1
    find "${staging_destination}" -type f -exec chmod go-w {} + || return 1
    pkg_staging "${PKG_CODE}" "${VERSION}" "${staging_destination}" "${recipe_directory}"
}
