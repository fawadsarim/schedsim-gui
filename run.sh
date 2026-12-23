#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: ./run.sh [--test | --clean | --cli [schedsim options] | --help]

  (no option)  Build changed targets and launch the GTK application
  --test       Build and run the complete test suite
  --clean      Clean, rebuild the application, then launch it
  --cli        Run the headless engine; pass its options after --cli
  --help       Show this help
EOF
}

mode="gui"
if (($# > 0)); then
    case "$1" in
        --help|-h)
            usage
            exit 0
            ;;
        --test)
            mode="test"
            shift
            ;;
        --clean)
            mode="clean"
            shift
            ;;
        --cli)
            mode="cli"
            shift
            ;;
        *)
            printf 'Error: unknown option: %s\n' "$1" >&2
            usage >&2
            exit 2
            ;;
    esac
fi

if [[ "$mode" != "cli" && $# -ne 0 ]]; then
    printf 'Error: this option does not accept additional arguments.\n' >&2
    usage >&2
    exit 2
fi

root_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
cd "$root_dir"

apt_packages="build-essential pkg-config libgtk-4-dev libadwaita-1-dev libjson-glib-dev libcairo2-dev libfontconfig1-dev"
missing=()
for command_name in gcc make pkg-config; do
    if ! command -v "$command_name" >/dev/null 2>&1; then
        missing+=("$command_name")
    fi
done

if command -v pkg-config >/dev/null 2>&1 &&
   ! pkg-config --exists gtk4 libadwaita-1 json-glib-1.0 cairo fontconfig; then
    missing+=("GTK4/libadwaita/json-glib/Cairo/fontconfig development files")
fi

if ((${#missing[@]} > 0)); then
    printf 'Missing required build dependencies: %s\n' "${missing[*]}" >&2
    printf 'Install them with:\n  sudo apt install %s\n' "$apt_packages" >&2
    exit 1
fi

case "$mode" in
    test)
        make -C "$root_dir" test
        ;;
    clean)
        make -C "$root_dir" clean
        make -C "$root_dir" all
        exec "$root_dir/build/schedsim-gui"
        ;;
    cli)
        make -C "$root_dir" build/schedsim build/worker
        exec "$root_dir/build/schedsim" "$@"
        ;;
    gui)
        make -C "$root_dir" all
        exec "$root_dir/build/schedsim-gui"
        ;;
esac
