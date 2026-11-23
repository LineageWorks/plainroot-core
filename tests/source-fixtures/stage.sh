#!/usr/bin/env bash
# Staged SDK
if [[ -d "${PWD}/build" ]]; then
    cat <<'EOF_STAGE'
café: $value is literal
EOF_STAGE
fi
