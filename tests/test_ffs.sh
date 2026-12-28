#!/usr/bin/env bash
set -euo pipefail

FFS_BIN="${1:-./ffs}"
TMP_DIR=$(mktemp -d /tmp/ffs_test.XXXXXX)
IMG_SMALL="$TMP_DIR/flash_2m.bin"
IMG_BIG="$TMP_DIR/flash_12m.bin"
OUT_DIR="$TMP_DIR/extracted"

cleanup() {
    rm -rf "$TMP_DIR"
}
trap cleanup EXIT

mkdir -p "$OUT_DIR"

pass() { echo -e "\e[32m[PASS]\e[0m $1"; }
fail() { echo -e "\e[31m[FAIL]\e[0m $1"; exit 1; }

if [[ ! -x "$FFS_BIN" ]]; then
    fail "Binary '$FFS_BIN' not found or not executable"
fi

get_free_sectors() {
    local img="$1"
    "$FFS_BIN" -f "$img" | awk '/Data Space/ {print $4}'
}

verify_roundtrip() {
    local img="$1"
    local src="$2"
    local ffs_name="$3"
    local base_name
    base_name=$(basename "$ffs_name")

    "$FFS_BIN" -y -f "$img" -w "$src" >/dev/null
    "$FFS_BIN" -y -f "$img" -O "$OUT_DIR" -r "$ffs_name" >/dev/null

    if cmp -s "$src" "$OUT_DIR/$base_name"; then
        pass "Roundtrip match: $ffs_name ($(stat -c%s "$src") bytes)"
    else
        fail "Data mismatch on $ffs_name!"
    fi
}

echo "=== Starting FFS Test Suite in $TMP_DIR ==="

# 1. Initialize 2MB image and record baseline free sectors
"$FFS_BIN" -y -f "$IMG_SMALL" -s 2M >/dev/null
BASE_FREE=$(get_free_sectors "$IMG_SMALL")
echo "Baseline free sectors (2M image): $BASE_FREE"

# 2. Boundary file sizes: 0B, 56KB (14 direct), 56KB+256B (1 indirect), 600KB (2nd indirect page)
: > "$TMP_DIR/empty.bin"
"$FFS_BIN" -y -f "$IMG_SMALL" -w "$TMP_DIR/empty.bin" >/dev/null
"$FFS_BIN" -y -f "$IMG_SMALL" -O "$OUT_DIR" -r "empty.bin" >/dev/null
[[ $(stat -c%s "$OUT_DIR/empty.bin") -eq 0 ]] && pass "Empty file (0 B)" || fail "Empty file size != 0"

dd if=/dev/urandom of="$TMP_DIR/exact_56k.bin" bs=256 count=224 status=none
verify_roundtrip "$IMG_SMALL" "$TMP_DIR/exact_56k.bin" "exact_56k.bin"
"$FFS_BIN" -f "$IMG_SMALL" -i "exact_56k.bin" | grep -q "0 indirect sectors" \
    && pass "56 KB uses 0 indirect sectors" || fail "56 KB unexpectedly allocated indirect sector"

dd if=/dev/urandom of="$TMP_DIR/over_56k.bin" bs=256 count=225 status=none
verify_roundtrip "$IMG_SMALL" "$TMP_DIR/over_56k.bin" "over_56k.bin"
"$FFS_BIN" -f "$IMG_SMALL" -i "over_56k.bin" | grep -q "1 indirect sectors" \
    && pass "56 KB + 256 B switched to 1 indirect sector" || fail "Failed transition to indirect sector"

dd if=/dev/urandom of="$TMP_DIR/test_600k.bin" bs=256 count=2400 status=none
verify_roundtrip "$IMG_SMALL" "$TMP_DIR/test_600k.bin" "test_600k.bin"

# Verify DIRTY.MAP was NOT created yet during pure writes
if "$FFS_BIN" -f "$IMG_SMALL" | grep -q "DIRTY.MAP"; then
    fail "DIRTY.MAP should not exist before first delete/overwrite"
else
    pass "Lazy DIRTY.MAP deferred during pure writes"
fi

# 3. Delete all files and check for bitmap sector leaks (1 sector is now used by lazy DIRTY.MAP)
"$FFS_BIN" -f "$IMG_SMALL" -d "empty.bin" "exact_56k.bin" "over_56k.bin" "test_600k.bin" >/dev/null
"$FFS_BIN" -f "$IMG_SMALL" | grep -q "DIRTY.MAP" \
    && pass "Lazy DIRTY.MAP created on first delete" || fail "DIRTY.MAP was not created on delete"

AFTER_DEL_FREE=$(get_free_sectors "$IMG_SMALL")
EXPECTED_FREE=$((BASE_FREE - 1))
if [[ "$EXPECTED_FREE" -eq "$AFTER_DEL_FREE" ]]; then
    pass "No sector leaks after delete ($AFTER_DEL_FREE free, 1 used by DIRTY.MAP)"
else
    fail "Sector leak detected! Expected: $EXPECTED_FREE, After: $AFTER_DEL_FREE"
fi

# 4. Chained indirect sectors (> 8.2 MB on 12 MB image)
"$FFS_BIN" -y -f "$IMG_BIG" -s 12M >/dev/null
BIG_BASE_FREE=$(get_free_sectors "$IMG_BIG")

dd if=/dev/urandom of="$TMP_DIR/test_9m.bin" bs=256 count=36864 status=none
verify_roundtrip "$IMG_BIG" "$TMP_DIR/test_9m.bin" "test_9m.bin"
"$FFS_BIN" -f "$IMG_BIG" -i "test_9m.bin" | grep -q "(+1 chained)" \
    && pass "9 MB file properly chained 2nd indirect sector (+1 chained)" || fail "Chained indirect sector missing"

"$FFS_BIN" -f "$IMG_BIG" -d "test_9m.bin" >/dev/null
BIG_AFTER_FREE=$(get_free_sectors "$IMG_BIG")
BIG_EXPECTED_FREE=$((BIG_BASE_FREE - 1))
[[ "$BIG_EXPECTED_FREE" -eq "$BIG_AFTER_FREE" ]] \
    && pass "9 MB chained sectors fully freed ($BIG_AFTER_FREE free, 1 used by DIRTY.MAP)" \
    || fail "Leak in chained sectors! Expected: $BIG_EXPECTED_FREE, After: $BIG_AFTER_FREE"

# 5. Long filename truncation prompt (decline 'n' vs accept 'y') + rewrite over dirty sector
LONG_FILE="$TMP_DIR/sdcard_mass_storage_controller_latest.tar.gz"
TRUNC_NAME="sdcard_mass_storage_controller_l"
dd if=/dev/urandom of="$LONG_FILE" bs=256 count=10 status=none

if printf "n\n" | "$FFS_BIN" -f "$IMG_SMALL" -w "$LONG_FILE" >/dev/null 2>&1; then
    fail "Long filename should have aborted on 'n'"
else
    pass "Long filename prompt aborted cleanly on 'n'"
fi

printf "y\n" | "$FFS_BIN" -f "$IMG_SMALL" -w "$LONG_FILE" >/dev/null
"$FFS_BIN" -y -f "$IMG_SMALL" -O "$OUT_DIR" -r "$TRUNC_NAME" >/dev/null
if cmp -s "$LONG_FILE" "$OUT_DIR/$TRUNC_NAME"; then
    pass "Long filename truncated to 32 chars and verified (reclaimed dirty sector cleanly)"
else
    ls -la "$LONG_FILE" "$OUT_DIR/$TRUNC_NAME"
    cmp "$LONG_FILE" "$OUT_DIR/$TRUNC_NAME" || true
    fail "Truncated file mismatch"
fi

# 6. Protected file (-a p) cannot be overwritten or deleted
"$FFS_BIN" -y -f "$IMG_SMALL" -a p -w "$TMP_DIR/empty.bin" >/dev/null
if "$FFS_BIN" -y -f "$IMG_SMALL" -w "$TMP_DIR/empty.bin" >/dev/null 2>&1; then
    fail "Protected file should not be overwritten"
else
    pass "Protected file write blocked"
fi

if "$FFS_BIN" -f "$IMG_SMALL" -d "empty.bin" >/dev/null 2>&1; then
    fail "Protected file should not be deleted"
else
    pass "Protected file delete blocked"
fi

# 7. Rollback on out-of-space (dirty_sector != 0, DIRTY.MAP already exists)
FREE_BEFORE_OOS=$(get_free_sectors "$IMG_SMALL")
dd if=/dev/urandom of="$TMP_DIR/too_big.bin" bs=1024 count=2500 status=none
if "$FFS_BIN" -y -f "$IMG_SMALL" -w "$TMP_DIR/too_big.bin" >/dev/null 2>&1; then
    fail "Oversized write should have failed"
fi
FREE_AFTER_OOS=$(get_free_sectors "$IMG_SMALL")
[[ "$FREE_BEFORE_OOS" -eq "$FREE_AFTER_OOS" ]] \
    && pass "Out-of-space rollback preserved bitmap ($FREE_AFTER_OOS free)" \
    || fail "Out-of-space leaked sectors ($FREE_BEFORE_OOS -> $FREE_AFTER_OOS)"

# 8. Rollback on out-of-space on a FRESH image (dirty_sector == 0).
#    This is where the original err_no_space bug manifested: sectors were
#    freed without dirty-tracking, so subsequent writes could reuse them
#    without physical erase, leaking stale tail data into new files.
FRESH_IMG="$TMP_DIR/flash_fresh.bin"
"$FFS_BIN" -y -f "$FRESH_IMG" -s 2M >/dev/null
FRESH_FREE=$(get_free_sectors "$FRESH_IMG")
echo "Fresh image baseline free sectors: $FRESH_FREE"

if "$FFS_BIN" -f "$FRESH_IMG" | grep -q "DIRTY.MAP"; then
    fail "Fresh image should not have DIRTY.MAP yet"
fi

if "$FFS_BIN" -y -f "$FRESH_IMG" -w "$TMP_DIR/too_big.bin" >/dev/null 2>&1; then
    fail "Oversized write should have failed on fresh image"
fi

# With the fix: DIRTY.MAP must be created BEFORE freeing sectors.
if "$FFS_BIN" -f "$FRESH_IMG" | grep -q "DIRTY.MAP"; then
    pass "OOS rollback created DIRTY.MAP before freeing sectors"
else
    fail "OOS rollback freed sectors without DIRTY.MAP (silent corruption risk)"
fi

FRESH_AFTER=$(get_free_sectors "$FRESH_IMG")
FRESH_EXPECTED=$((FRESH_FREE - 1))
[[ "$FRESH_AFTER" -eq "$FRESH_EXPECTED" ]] \
    && pass "Fresh-image OOS: free=$FRESH_AFTER (expected $FRESH_EXPECTED, 1 for DIRTY.MAP)" \
    || fail "Fresh-image OOS: free=$FRESH_AFTER (expected $FRESH_EXPECTED)"

# Safe reuse: sectors touched by the failed write must be erased (Pass 2)
# before reuse. If they aren't, the new file's tail will contain stale data.
dd if=/dev/urandom of="$TMP_DIR/reuse_small.bin" bs=256 count=10 status=none
verify_roundtrip "$FRESH_IMG" "$TMP_DIR/reuse_small.bin" "reuse_small.bin"

dd if=/dev/urandom of="$TMP_DIR/reuse_big.bin" bs=256 count=200 status=none
verify_roundtrip "$FRESH_IMG" "$TMP_DIR/reuse_big.bin" "reuse_big.bin"

# 9. The first overwrite in a fresh image creates DIRTY.MAP: it must not take the slot
#    of the new file. Small files after it must not get old data of the freed sector.
OVER_IMG="$TMP_DIR/flash_over.bin"
"$FFS_BIN" -y -f "$OVER_IMG" -s 2M >/dev/null
OVER_FREE=$(get_free_sectors "$OVER_IMG")
dd if=/dev/urandom of="$TMP_DIR/over.bin" bs=256 count=16 status=none
verify_roundtrip "$OVER_IMG" "$TMP_DIR/over.bin" "over.bin"
verify_roundtrip "$OVER_IMG" "$TMP_DIR/over.bin" "over.bin"
if "$FFS_BIN" -f "$OVER_IMG" | grep -q "DIRTY.MAP"; then
    pass "DIRTY.MAP is there after the first overwrite"
else
    fail "DIRTY.MAP is lost after the first overwrite"
fi

for name in small1.bin small2.bin small3.bin; do
    dd if=/dev/urandom of="$TMP_DIR/$name" bs=256 count=1 status=none
    verify_roundtrip "$OVER_IMG" "$TMP_DIR/$name" "$name"
done
OVER_AFTER=$(get_free_sectors "$OVER_IMG")
[[ "$OVER_AFTER" -eq $((OVER_FREE - 5)) ]] \
    && pass "No sector leaks after the overwrite ($OVER_AFTER free: 4 files and DIRTY.MAP)" \
    || fail "Leak after the overwrite ($OVER_FREE -> $OVER_AFTER, must be 5 less)"

echo "=== All tests passed successfully! ==="
