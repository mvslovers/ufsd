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
    loadlib=MVSLOVER.UFSD.LOADLIB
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

# stop_ufsd   P UFSD; waits for UFSD099I, or for the answer that it is not running
stop_ufsd() {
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

# copy_modules   UFSD.DEV.LINKLIB -> $loadlib (UFSD must be stopped)
copy_modules() {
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

# start_ufsd   S UFSD; waits for the banner
start_ufsd() {
    local n
    n=$(count "UFSD001I UFSD ")
    console "/S UFSD" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up"
}

# swap_in   stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib, start UFSD again
swap_in() {
    echo "== stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib, start UFSD"
    stop_ufsd
    copy_modules
    start_ufsd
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
