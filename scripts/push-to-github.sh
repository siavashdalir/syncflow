#!/usr/bin/env bash
set -euo pipefail

REPO_URL="${SYNCFLOW_GIT_URL:-https://github.com/siavashdalir/syncflow.git}"
BRANCH="${SYNCFLOW_GIT_BRANCH:-main}"
SOURCE_DIR="$(cd "$(dirname "$0")/.." && pwd)"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

command -v git >/dev/null 2>&1 || { echo "git is required" >&2; exit 1; }

git clone --branch "$BRANCH" "$REPO_URL" "$WORK_DIR/repo"
# Copy this source tree over the existing initial repository history, leaving
# the cloned .git directory intact and allowing Git to record the Xlive gitlink.
tar --exclude='./.git' --exclude='./build' --exclude='./third_party/xlive' \
    -C "$SOURCE_DIR" -cf - . | tar -C "$WORK_DIR/repo" -xf -

cd "$WORK_DIR/repo"
git submodule sync --recursive
git submodule update --init --recursive
git add -A
if git diff --cached --quiet; then
  echo "No changes to push."
  exit 0
fi

git -c user.name="SyncFlow Source Import" \
    -c user.email="syncflow-import@users.noreply.github.com" \
    commit -m "Add native Xlive SyncFlow workspace, editor and sandbox"
git push origin "$BRANCH"
echo "Pushed SyncFlow to $REPO_URL ($BRANCH)."
