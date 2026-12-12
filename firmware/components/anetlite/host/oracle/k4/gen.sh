#!/bin/sh
# Writes tests/testdata/k4-1.json: ANetCore's Open on values under inner key
# 14 and key 64 (CORE-K4), the reference for the opener's generic values.
# Usage: host/oracle/k4/gen.sh [ANetCore repository]   (run from host/)
set -eu
repo=${1:-${ANETCORE_REPO:-/data/projs/anet-research/ANetCore}}
commit=3deafe4
dir=build/anetcore-k4
rm -rf "$dir"
mkdir -p "$dir"
git -C "$repo" archive "$commit" | tar -x -C "$dir"
cp oracle/k4/cardk4_test.go "$dir/seal/zz_cardk4_test.go"
out=$(pwd)/tests/testdata/k4-1.json
(cd "$dir" && CARDK4_OUT="$out" GOFLAGS=-mod=mod go test ./seal -run TestCardK4 -count=1)
