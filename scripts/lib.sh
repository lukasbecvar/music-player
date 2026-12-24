# Shared output helpers for build.sh, start.sh and clean.sh (POSIX sh, sourced).
#
# Colours are used only when stdout and stderr are terminals and neither NO_COLOR nor CI is set
# (GitHub Actions sets CI=true), so logs and redirected output stay plain text.
# Inside the compiler container build.sh prints "@@mp:<kind> <text>" marker lines (MP_MARKERS=1);
# mp_stream turns them back into script messages, everything else is indented as tool output.
if [ -t 1 ] && [ -t 2 ] && [ -z "${NO_COLOR:-}" ] && [ -z "${CI:-}" ]; then
    MP_BOLD=$(printf '\033[1m') MP_DIM=$(printf '\033[2m') MP_RESET=$(printf '\033[0m')
    MP_RED=$(printf '\033[31m') MP_GREEN=$(printf '\033[32m') MP_YELLOW=$(printf '\033[33m') MP_BLUE=$(printf '\033[34m')
    MP_PIPE='  │ '
else
    MP_BOLD='' MP_DIM='' MP_RESET='' MP_RED='' MP_GREEN='' MP_YELLOW='' MP_BLUE=''
    MP_PIPE='  | '
fi
MP_GHA=${GITHUB_ACTIONS:-}
MP_START=$(date +%s)

# step header, success, warning (stderr), error (stderr), plain detail line
mp_step() { printf '%s==>%s %s%s%s\n' "$MP_BLUE$MP_BOLD" "$MP_RESET" "$MP_BOLD" "$*" "$MP_RESET"; }
mp_ok() { printf '%s✓%s %s\n' "$MP_GREEN" "$MP_RESET" "$*"; }
mp_warn() { printf '%s! %s%s\n' "$MP_YELLOW" "$*" "$MP_RESET" >&2; }
mp_error() { printf '%s✗ %s%s\n' "$MP_RED" "$*" "$MP_RESET" >&2; }
mp_info() { printf '  %s\n' "$*"; }

# inside the container: plain messages, or markers when the host script formats them
mp_mark()
{
    _mp_kind=$1
    shift
    if [ -n "${MP_MARKERS:-}" ]; then
        printf '@@mp:%s %s\n' "$_mp_kind" "$*"
    else
        case $_mp_kind in
        step) mp_step "$@" ;;
        ok) mp_ok "$@" ;;
        *) mp_warn "$@" ;;
        esac
    fi
}

# reads tool output on stdin: markers become messages, other lines are indented
mp_indent()
{
    while IFS= read -r _mp_line || [ -n "$_mp_line" ]; do
        case $_mp_line in
        '@@mp:step '*) mp_step "${_mp_line#@@mp:step }" ;;
        '@@mp:ok '*) mp_ok "${_mp_line#@@mp:ok }" ;;
        '@@mp:warn '*) mp_warn "${_mp_line#@@mp:warn }" ;;
        *) printf '%s%s%s%s\n' "$MP_DIM" "$MP_PIPE" "$MP_RESET" "$_mp_line" ;;
        esac
    done
}

# mp_stream TITLE COMMAND... runs an external command with its output (stdout and stderr) set off from the script's messages and returns the command's exit status unchanged
mp_stream()
{
    _mp_title=$1
    shift
    [ -z "$MP_GHA" ] || printf '::group::%s\n' "$_mp_title"
    _mp_status_file=$(mktemp)
    { "$@" 2>&1 && echo 0 >"$_mp_status_file" || echo $? >"$_mp_status_file"; } | mp_indent
    _mp_status=$(cat "$_mp_status_file")
    rm -f "$_mp_status_file"
    [ -z "$MP_GHA" ] || printf '::endgroup::\n'
    return "$_mp_status"
}

# seconds since the script started, as "1m 05s" / "12s"
mp_elapsed()
{
    _mp_s=$(($(date +%s) - MP_START))
    if [ "$_mp_s" -ge 60 ]; then
        printf '%dm %02ds' $((_mp_s / 60)) $((_mp_s % 60))
    else
        printf '%ds' "$_mp_s"
    fi
}
