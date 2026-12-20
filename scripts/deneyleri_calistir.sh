#!/bin/bash
# Bes deneyi sirayla sessiz modda (-q) calistirir. Deney 3 bir de --sirali ile kosulur.
# Her kosunun tam logu outputs/<deney>.log dosyasina, ozeti program tarafindan yazilir.
# Her deney 60 sn surdugu icin toplam yaklasik 6 dakika surer.

set -e
cd "$(dirname "$0")/.."

make

kos() {
    echo
    echo "===== $* ====="
    ./uretici_tuketici "$@" -q
}

kos configs/deney1.conf
kos configs/deney2.conf
kos configs/deney3.conf
kos configs/deney3.conf --sirali
kos configs/deney4.conf
kos configs/deney5.conf

echo
echo "Butun deneyler bitti. Loglar ve ozetler outputs/ klasorunde."
