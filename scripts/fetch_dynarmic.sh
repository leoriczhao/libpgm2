#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="${ROOT}/third_party/dynarmic"
PINNED_COMMIT="9d4582339990d4eae53f1dc7160686920fc2075c"

if [[ -d "${DEST}/.git" ]]; then
  HEAD_SHA="$(git -C "${DEST}" rev-parse HEAD)"
  echo "dynarmic already present at ${DEST} (HEAD=${HEAD_SHA})"
  exit 0
fi

mkdir -p "${DEST}"
git -C "${DEST}" init -q
git -C "${DEST}" remote add origin https://github.com/yuzu-mirror/dynarmic.git
if git -C "${DEST}" fetch --depth=1 origin "${PINNED_COMMIT}" 2>/dev/null; then
  git -C "${DEST}" checkout -q FETCH_HEAD
else
  git -C "${DEST}" fetch --depth=1 origin
  git -C "${DEST}" checkout -q FETCH_HEAD
fi

HEAD_SHA="$(git -C "${DEST}" rev-parse HEAD)"
echo "checked out dynarmic HEAD=${HEAD_SHA} (expected ${PINNED_COMMIT})"
