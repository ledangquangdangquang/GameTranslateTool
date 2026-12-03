#!/usr/bin/env bash
# Build UnityTL on Linux: dist/unitytl-cli and dist/unitytl-web.
# Needs g++ (C++17) and zlib dev headers. The Dear ImGui + DirectX 11 window is
# Windows-only; on Linux the GUI is served as a local web app (unitytl-web).
set -e
cd "$(dirname "$0")"
make -j"$(nproc)"
echo
echo "Xong: dist/unitytl-cli, dist/unitytl-web (mo http://127.0.0.1:8750)"
