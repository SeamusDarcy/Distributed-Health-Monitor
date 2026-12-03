#!/bin/sh
set -eu

wrapper=$1
fixture=$(mktemp -d)
trap 'rm -rf -- "$fixture"' EXIT

cat > "$fixture/restic" <<'EOF'
#!/bin/sh
set -eu
test "$#" -eq 7
test "$2" = "$RESTIC_REPOSITORY"
test "$4" = "$RESTIC_PASSWORD_FILE"
test "$7" = "$DHM_BACKUP_SOURCE"
EOF
chmod +x "$fixture/restic"

export PATH="$fixture:$PATH"
export RESTIC_REPOSITORY="$fixture/repository with spaces"
export RESTIC_PASSWORD_FILE="$fixture/password file"
export DHM_BACKUP_SOURCE="$fixture/source directory"
export DHM_BACKUP_STATUS_FILE="$fixture/status file"

printf '%s\n' '{"finished_at": 0, "exit_code": 1}' > "$DHM_BACKUP_STATUS_FILE"
exec 3< "$DHM_BACKUP_STATUS_FILE"
"$wrapper"

# Readers that opened the old file still see the complete old record.
test "$(cat <&3)" = '{"finished_at": 0, "exit_code": 1}'
grep -Eq '^\{"finished_at": [1-9][0-9]*, "exit_code": 0\}$' "$DHM_BACKUP_STATUS_FILE"
