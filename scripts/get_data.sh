#!/usr/bin/env bash
# Downloads the public datasets into ./data (or $PLASTICA_DATA).
set -euo pipefail
DATA="${PLASTICA_DATA:-$(cd "$(dirname "$0")/.." && pwd)/data}"
mkdir -p "$DATA" && cd "$DATA"
# CWRU Bearing Data Center (NumPy copy): drive end 48 kHz + normal, and the 12 kHz recordings at 1772/1797 rpm
if [ ! -d CWRU_Bearing_NumPy ]; then
  git clone --depth 1 --filter=blob:none --no-checkout https://github.com/srigas/CWRU_Bearing_NumPy.git
  (cd CWRU_Bearing_NumPy && git ls-tree -r --name-only HEAD | grep -E 'DE48|Normal|/17(72|97)_.*DE12' > /tmp/pl_sel.txt \
     && git checkout HEAD --pathspec-from-file=/tmp/pl_sel.txt)
fi
# UCI HAR (second domain)
if [ ! -d HumanActivityRecognition ]; then
  git clone --depth 1 --filter=blob:none --no-checkout https://github.com/juandapradam12/HumanActivityRecognition.git
  (cd HumanActivityRecognition && git checkout HEAD -- X_train.txt X_test.txt y_train.txt y_test.txt)
fi
echo "data in $DATA"
