# stclib.sh -- what the scripts that drive the running started task share.
#
# Sourced, not run.  The environment is the one `mvsce-target up NAME` /
# `mvsce-target status NAME` prints (MBT_TARGET_*, MVSCE_TARGET_NAME); nothing
# is read from ~/.mbt/targets.toml, so no real system can be reached by
# accident.  The includer sets `tmp` (a scratch directory) and `fail=0`, and
# calls stc_env before anything else.

die() { echo "$(basename "$0"): $*" >&2; exit 2; }

stc_env() {
    [ -n "${MVSCE_TARGET_NAME:-}" ] ||
        die "MVSCE_TARGET_NAME is not set: run it in the environment of a throwaway container"
    for v in MBT_TARGET_MVSMF_URL MBT_TARGET_MVSMF_USER MBT_TARGET_MVSMF_PASSWORD \
             MBT_TARGET_HERCULES_URL MBT_TARGET_HERCULES_USER MBT_TARGET_HERCULES_PASSWORD; do
        [ -n "${!v:-}" ] || die "$v is not set"
    done
    case "$MBT_TARGET_MVSMF_URL" in
        http://127.0.0.1:*|http://localhost:*) ;;
        *) die "MBT_TARGET_MVSMF_URL must be loopback" ;;
    esac
    mvsmf="$MBT_TARGET_MVSMF_URL/zosmf"
    mauth="$MBT_TARGET_MVSMF_USER:$MBT_TARGET_MVSMF_PASSWORD"
    hauth="$MBT_TARGET_HERCULES_USER:$MBT_TARGET_HERCULES_PASSWORD"
    stc_loadlib
    # mbt gives a test job 120 s unless told otherwise; on a busy host a job
    # takes longer, and the script would go on (and stop UFSD) under it
    export MBT_TEST_TIMEOUT=${MBT_TEST_TIMEOUT:-900}
}

# stc_loadlib   sets $loadlib, the library the started task runs from: the
# STEPLIB of the procedure UFSD, read from the procedure libraries.  The images
# do not give that library the same name.  Anything but exactly one data set
# name ends the script.
stc_loadlib() {
    local lib resp code found=""
    for lib in SYS1.PROCLIB SYS2.PROCLIB; do
        resp=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -w '\n%{http_code}' \
               "$mvsmf/restfiles/ds/$lib(UFSD)") || die "cannot read $lib(UFSD)"
        code=${resp##*$'\n'}
        case "$code" in
            200) found+=$(printf '%s\n' "${resp%$'\n'*}" | python3 -c '
import re, sys
steplib = False
pending = None
for line in sys.stdin.read().replace("\r", "").split("\n"):
    line = line[:71].rstrip()
    if not line.startswith("//") or line.startswith("//*"):
        continue
    if pending is None:
        m = re.match(r"//(\S*)\s+(\S+)\s*(\S*)", line)
        if not m:
            continue
        name, op, operands = m.groups()
    else:
        name, op, operands = pending[0], pending[1], pending[2] + line[2:].strip().split(" ")[0]
    if operands.endswith(","):
        pending = (name, op, operands)
        continue
    pending = None
    # a DD without a name continues the concatenation of the one before it
    steplib = op == "DD" and (name == "STEPLIB" or (steplib and name == ""))
    if steplib:
        d = re.search(r"(?:^|,)(?:DSN|DSNAME)=([^,]*)", operands)
        print(d.group(1) if d else "?")
')$'\n' ;;
            404) ;;
            *) die "cannot read $lib(UFSD): HTTP $code" ;;
        esac
    done
    loadlib=$(printf '%s' "$found" | sed '/^$/d' | sort -u)
    [[ "$loadlib" =~ ^[A-Z0-9$#@.-]+$ ]] ||
        die "cannot tell the library of the UFSD procedure: STEPLIB of UFSD in SYS1.PROCLIB and SYS2.PROCLIB is '$(echo $loadlib)'"
}

# stc_testlib   sets $testlib, the test library `mbt test --mvs` deploys to:
# <HLQ>.UFSD.<VRM of the version in mbt.toml>.TESTLIB (2.0.0-rc1 is V2R0M0R1,
# 2.0.0-dev is V2R0M0D).  TESTLIB=dsn names another one.
stc_testlib() {
    local toml v vrm
    if [ -n "${TESTLIB:-}" ]; then testlib=$TESTLIB; return; fi
    [ -n "${MBT_TARGET_HLQ:-}" ] || die "MBT_TARGET_HLQ is not set"
    toml=$(dirname "${BASH_SOURCE[0]}")/../../mbt.toml
    v=$(sed -n '/^\[project\]/,/^\[[a-z]/s/^version *= *"\([^"]*\)".*/\1/p' "$toml")
    [[ "$v" =~ ^([0-9]+)\.([0-9]+)\.([0-9]+)(-dev|-rc([0-9]+))?$ ]] ||
        die "cannot read the version of $toml: '$v'"
    vrm=V${BASH_REMATCH[1]}R${BASH_REMATCH[2]}M${BASH_REMATCH[3]}
    case "${BASH_REMATCH[4]}" in
        -dev) vrm+=D ;;
        -rc*) vrm+=R${BASH_REMATCH[5]} ;;
        *) ;;                           # a release: no suffix
    esac
    testlib=$MBT_TARGET_HLQ.UFSD.$vrm.TESTLIB
}

# stc_disk_access PROFILE...   let the started task write the test disks of a
# script.  Where the RAKF users of the container know the group UFSROOT, UFSD
# runs in it, and DATASET * gives that group READ only.  Each PROFILE (a data
# set name, or a prefix ending in ".*") is added to the RAKF profiles with the
# lines DATASET * has, plus UPDATE for UFSROOT: only one profile applies to a
# data set, so without those lines the user of the target would lose its own
# access.  Without the group nothing is done.  For a throwaway container only.
# No "... | grep -q" here: grep leaves at the first match, the writer gets
# SIGPIPE, and with pipefail a line that is there counts as missing.
stc_disk_access() {
    local cntl="$mvsmf/restfiles/ds/SYS1.SECURE.CNTL" users profiles base new="" name line n
    users=$(curl -s -f -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$cntl(USERS)") ||
        die "cannot read SYS1.SECURE.CNTL(USERS)"
    # user in columns 1-8, group in columns 10-17
    LC_ALL=C grep -a -q '^.\{9\}UFSROOT ' <<< "$users" || return 0
    profiles=$(curl -s -f -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$cntl(PROFILES)") ||
        die "cannot read SYS1.SECURE.CNTL(PROFILES)"
    profiles=${profiles//$'\r'/}
    # class in columns 1-8, name in 9-52, group in 53-60, access from 61
    base=$(printf '%s\n' "$profiles" | grep -a "^DATASET \* \{43\}")
    [ -n "$base" ] || die "SYS1.SECURE.CNTL(PROFILES) has no DATASET * lines"
    # a UFSROOT line of DATASET * would be a second key next to the one added
    base=$(grep -a -v '^.\{52\}UFSROOT ' <<< "$base")
    for name in "$@"; do
        line=$(printf 'DATASET %-44s%-8s%s' "$name" UFSROOT UPDATE)
        grep -a -q -x -F -- "$line" <<< "$profiles" && continue
        while IFS= read -r n; do
            new+=$(printf 'DATASET %-44s%s' "$name" "${n:52}")$'\n'
        done <<< "$base"
        new+=$line$'\n'
    done
    [ -n "$new" ] || return 0
    echo "== RAKF: UPDATE for UFSROOT on $*"
    printf '%s\n%s' "$profiles" "$new" |
        curl -s -f -o /dev/null -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "Content-Type: text/plain" \
             --data-binary @- -X PUT "$cntl(PROFILES)" || die "cannot write SYS1.SECURE.CNTL(PROFILES)"
    n=$(count "RAKF PROFILES UPDATED")
    console "/S RAKFPROF" 1 >/dev/null
    wait_for "RAKF PROFILES UPDATED" $((n + 1)) 60 || die "RAKF did not reload the profiles"
}

# console "COMMAND" [COUNT]   send an operator command (no command: only fetch)
# Without a COUNT the whole console log comes back: a count() of an old message
# must not lose it when 4000 lines of tests have been written since (#323).
console() {
    local cmd
    cmd=$(python3 -c 'import sys,urllib.parse; print(urllib.parse.quote(sys.argv[1]))' "${1:-}")
    curl -s -u "$hauth" \
        "$MBT_TARGET_HERCULES_URL/cgi-bin/tasks/syslog?command=$cmd&msgcount=${2:-100000}" |
        sed 's/<[^>]*>//g' | grep -a -v '^\s*$'
}

# count PATTERN       how often the console log holds a line with PATTERN
count() { console "" | grep -a -c -F -- "$1"; }

# wait_for PATTERN N SECONDS   until the log holds at least N such lines
wait_for() {
    local pat=$1 n=$2 t=$3 i
    for ((i = 0; i < t; i++)); do
        [ "$(count "$pat")" -ge "$n" ] && return 0
        sleep 1
    done
    return 1
}

# submit_job FILE   submit; prints "JOBNAME JOBID"
submit_job() {
    local resp jobname jobid
    resp=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "Content-Type: text/plain" \
           --data-binary @"$1" -X PUT "$mvsmf/restjobs/jobs") || return 1
    jobname=$(echo "$resp" | python3 -c 'import json,sys; print(json.load(sys.stdin)["jobname"])') || return 1
    jobid=$(echo "$resp" | python3 -c 'import json,sys; print(json.load(sys.stdin)["jobid"])') || return 1
    echo "$jobname $jobid"
}

# wait_job NAME JOBNAME JOBID   wait for the output, print "JOBNAME JOBID STATUS CC nnnn";
# the spool goes to $tmp/NAME.*
wait_job() {
    local name=$1 jobname=$2 jobid=$3 st i
    for ((i = 0; i < ${RUN_JOB_WAIT:-120}; i++)); do
        st=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$jobname/$jobid" |
             python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["status"], d.get("retcode"))')
        case "$st" in OUTPUT*) break ;; esac
        sleep 2
    done
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$jobname/$jobid/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"], f.get("stepname","-"))' |
    while read -r id dd step; do
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
            "$mvsmf/restjobs/jobs/$jobname/$jobid/files/$id/records" > "$tmp/$name.$id.$step.$dd.txt"
    done
    echo "$jobname $jobid $st" | tee "$tmp/$name.job"
}

# run_job NAME FILE   submit, wait for the output, print "JOBNAME JOBID STATUS CC nnnn";
# the spool goes to $tmp/NAME.*
run_job() {
    local ids
    ids=$(submit_job "$2") || return 1
    wait_job "$1" $ids
}

# job_ok NAME   the last job ended with CC 0000
job_ok() { grep -q 'CC 0000' "$tmp/$1.job"; }

# check "text" WANT GOT
check() {
    if [ "$2" = "$3" ]; then
        echo "PASS  $1 (want $2, got $3)"
    else
        echo "FAIL  $1 (want $2, got $3)"
        fail=1
    fi
}

# stc_stop   P UFSD; waits for UFSD099I, or for the answer that it is not running
stc_stop() {
    local n a i
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    a=$(count "IEE341I UFSD     NOT ACTIVE")
    console "/P UFSD" 1 >/dev/null
    for ((i = 0; i < 60; i++)); do
        [ "$(count "UFSD099I UFSD SHUTDOWN COMPLETE")" -gt "$n" ] && { sleep 3; return 0; }
        [ "$(count "IEE341I UFSD     NOT ACTIVE")" -gt "$a" ] && return 0
        sleep 1
    done
    die "UFSD did not stop"
}

# stc_copy   UFSD.DEV.LINKLIB -> $loadlib (UFSD must be stopped)
stc_copy() {
    cat > "$tmp/swap.jcl" <<JCL
//UFSSWAP  JOB (ACCT),'SWAP UFSD',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//COPY     EXEC PGM=IEBCOPY
//SYSPRINT DD  SYSOUT=*
//IN       DD  DSN=UFSD.DEV.LINKLIB,DISP=SHR
//OUT      DD  DSN=$loadlib,DISP=OLD
//SYSIN    DD  *
  COPY INDD=((IN,R)),OUTDD=OUT
  SELECT MEMBER=UFSD
  SELECT MEMBER=UFSDSVC
  SELECT MEMBER=UFSDCLNP
  SELECT MEMBER=UFSFMT
/*
//
JCL
    run_job swap "$tmp/swap.jcl" >/dev/null
    job_ok swap || die "the copy job failed: $(cat "$tmp/swap.job")"
}

# stc_start   S UFSD; waits for the banner
stc_start() {
    local n
    n=$(count "UFSD001I UFSD ")
    console "/S UFSD" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up"
}

# swap_in   stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib, start UFSD again
swap_in() {
    echo "== stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib, start UFSD"
    stc_stop
    stc_copy
    stc_start
}

# put_image FILE DSN   load FILE, byte for byte, into a RECFM=U BLKSIZE=4096 data
# set through mvsMF (what ufsd-utils upload does)
put_image() {
    local img=$1 dsn=$2 size blocks tracks base
    local h=(-H "X-CSRF-ZOSMF-HEADER: 1")
    size=$(stat -c %s "$img")
    [ $((size % 4096)) -eq 0 ] || die "image size $size is not a multiple of 4096"
    blocks=$((size / 4096))
    tracks=$(( (blocks + 3) / 4 + 4 ))         # 4 blocks of 4096 per 3350 track, plus slack
    base=$mvsmf/restfiles/ds/$dsn
    curl -s -o /dev/null -u "$mauth" "${h[@]}" -X DELETE "$base" || true
    curl -s -u "$mauth" "${h[@]}" -H "Content-Type: application/json" -X POST \
         -d "{\"dsorg\":\"PS\",\"alcunit\":\"TRK\",\"primary\":$tracks,\"secondary\":0,\"recfm\":\"U\",\"lrecl\":4096,\"blksize\":4096}" \
         -w "   allocate $dsn: $tracks tracks, HTTP %{http_code}\n" "$base"
    curl -s -u "$mauth" "${h[@]}" -H "Content-Type: application/octet-stream" -H "X-IBM-Data-Type: binary" \
         --data-binary @"$img" -X PUT -w "   upload $size bytes ($blocks blocks), HTTP %{http_code}\n" "$base"
}

# delete_ds DSN
delete_ds() {
    curl -s -o /dev/null -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -X DELETE "$mvsmf/restfiles/ds/$1" || true
}
