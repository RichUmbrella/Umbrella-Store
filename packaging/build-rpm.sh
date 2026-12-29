#!/usr/bin/bash
set -euo pipefail

project_dir=$(cd "$(dirname "$0")/.." && pwd)
spec="$project_dir/packaging/fedora-marketplace.spec"
version=$(rpmspec -q --srpm --qf '%{VERSION}' "$spec")
name="fedora-marketplace-$version"
build_root=$(mktemp -d)
trap 'rm -rf -- "$build_root"' EXIT

mkdir -p "$build_root"/{SOURCES,BUILD,BUILDROOT,RPMS,SRPMS,tmp} "$project_dir/dist"
mkdir "$build_root/$name"
cp -r -- "$project_dir"/{CMakeLists.txt,LICENSE,README.md,assets,packaging,qml,src,tests} "$build_root/$name/"
tar -C "$build_root" -czf "$build_root/SOURCES/$name.tar.gz" "$name"
rpmbuild --define "_topdir $build_root" --define "_tmppath $build_root/tmp" -ba "$spec"
binary_packages=("$build_root"/RPMS/*/"$name"-*.rpm)
source_packages=("$build_root"/SRPMS/"$name"-*.src.rpm)
rpmkeys --checksig --nosignature --define '_pkgverify_level digest' "${binary_packages[@]}" "${source_packages[@]}"

# Exercise the same executable and local-file path people get from the RPM.
review_root="$build_root/review"
mkdir -m 700 "$review_root" "$review_root/runtime"
(
    cd "$review_root"
    rpm2cpio "${binary_packages[0]}" | cpio --quiet -id './usr/bin/fedora-marketplace'
    printf '%s\n' "Invalid package fixture" > invalid.rpm
    export XDG_RUNTIME_DIR="$review_root/runtime" XDG_CONFIG_HOME="$review_root/config"
    export XDG_CACHE_HOME="$review_root/cache" XDG_DATA_HOME="$review_root/data"
    export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software LC_ALL=C
    for desktop in KDE GNOME; do
        XDG_CURRENT_DESKTOP="$desktop" ./usr/bin/fedora-marketplace --smoke-test "${binary_packages[0]}"
        if XDG_CURRENT_DESKTOP="$desktop" ./usr/bin/fedora-marketplace --smoke-test "$review_root/invalid.rpm" > invalid.log; then
            printf '%s\n' "The local RPM review accepted an invalid package on $desktop." >&2
            exit 1
        fi
        grep -q 'Malformed RPM' invalid.log
    done
)
find "$build_root/RPMS" "$build_root/SRPMS" -type f -name '*.rpm' -exec cp -- {} "$project_dir/dist/" \;
(
    cd "$project_dir/dist"
    sha256sum -- "${binary_packages[@]##*/}" "${source_packages[@]##*/}" > "SHA256SUMS-$version"
    sha256sum -c "SHA256SUMS-$version"
)
