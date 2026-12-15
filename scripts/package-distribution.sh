#!/usr/bin/env bash
set -euo pipefail

case "${1:-}" in
  linux-x86_64|macos-arm64) asset=$1 ;;
  *) echo "Usage: $0 {linux-x86_64|macos-arm64}" >&2; exit 2 ;;
esac

cd "$(dirname "$0")/.."
version=$(awk '$1 == "VERSION" {print $2; exit}' CMakeLists.txt)
if [[ ! "$version" =~ ^[0-9]+([.][0-9]+)*$ ]]; then
  echo "Invalid project version in CMakeLists.txt: $version" >&2
  exit 1
fi

package="tiny-mq-${version}-${asset}"
staging=$(mktemp -d)
trap 'rm -rf "$staging"' EXIT
destination="$staging/$package"
mkdir -p "$destination/bin" "$destination/etc" "$destination/share"
install -m 0755 cmake-build-releasewithdebuginfo/tiny_mq "$destination/bin/tiny_mq"
install -m 0644 server/configurations/tiny_mq.properties "$destination/etc/tiny_mq.properties"
install -m 0644 README.md LICENSE "$destination/share/"
if [[ -d docs/features ]]; then
  cp -R docs/features "$destination/share/docs"
fi
{
  printf 'version=%s\n' "$version"
  printf 'commit=%s\n' "${GITHUB_SHA:-$(git rev-parse HEAD)}"
  printf 'run=%s\n' "${GITHUB_RUN_ID:-local}"
  printf 'built=%s\n' "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
} > "$destination/share/build-info.txt"
tar -czf "$package.tar.gz" -C "$staging" "$package"
shasum -a 256 "$package.tar.gz" > "$package.tar.gz.sha256"
ls -lh "$package.tar.gz"
if [[ -n "${GITHUB_OUTPUT:-}" ]]; then
  printf 'pkg=%s\n' "$package" >> "$GITHUB_OUTPUT"
fi
