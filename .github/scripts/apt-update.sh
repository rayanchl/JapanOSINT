#!/usr/bin/env bash
# apt-get update for every Linux CI job (the seven "Install build dependencies"
# steps in .github/workflows/ci.yml call this, then install their own packages).
#
# 1. The runner image ships third-party apt repositories (packages.microsoft.com
#    and others) that none of our packages come from. One of them answering 403
#    made `apt-get update` exit 100 and failed a job before it built anything
#    (main 66988431, thread-sanitizer-source-category, 2026-12-11:
#    "Failed to fetch https://packages.microsoft.com/ubuntu/26.04/prod/dists/
#    resolute/InRelease 403 Forbidden"). We take them out of the sources first,
#    so update reads only the Ubuntu archive our packages are in. An error from
#    the Ubuntu archive itself still fails the step.
# 2. Some ubuntu-26.04 runners boot without the Ubuntu archive in their apt
#    sources (only packages.microsoft.com answers, then every package is
#    "Unable to locate": PRs #123 and #126, 2026-12-10). Add it back.
set -euo pipefail

shopt -s nullglob
for f in /etc/apt/sources.list.d/*; do
  case "$f" in
    *ubuntu*|*jo-ubuntu-archive*) ;;            # the Ubuntu archive, kept
    *)
      if grep -qiE 'archive\.ubuntu\.com|security\.ubuntu\.com|ports\.ubuntu\.com|azure\.archive\.ubuntu\.com' "$f"; then
        continue                                # names the Ubuntu archive, kept
      fi
      echo "apt-update.sh: not reading third-party source $f (no CI package comes from it)"
      sudo rm -f "$f"
      ;;
  esac
done

sudo apt-get update

if ! apt-cache policy | grep -q 'archive\.ubuntu\.com'; then
  echo "::warning::runner has no Ubuntu archive in its apt sources; adding archive.ubuntu.com"
  ls -l /etc/apt/sources.list /etc/apt/sources.list.d/ || true
  . /etc/os-release
  printf 'Types: deb\nURIs: http://archive.ubuntu.com/ubuntu\nSuites: %s %s-updates %s-security\nComponents: main universe\nSigned-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg\n' \
    "$VERSION_CODENAME" "$VERSION_CODENAME" "$VERSION_CODENAME" | sudo tee /etc/apt/sources.list.d/jo-ubuntu-archive.sources
  sudo apt-get update
fi
