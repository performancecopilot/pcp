#!/bin/sh
# 
# Copyright (c) 2014,2016 Red Hat.
# Copyright (c) 2009 Aconex.  All Rights Reserved.
# 
# This program is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation; either version 2 of the License, or (at your
# option) any later version.
# 
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
# or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
# for more details.
# 
# Cross-platform signal/event sender for Performance Co-Pilot utilities.
# Supports a minimal set of signals, used by PCP tools on all platforms.
#

. $PCP_DIR/etc/pcp.env

status=1
tmp=`mktemp -d "$PCP_TMPFILE_DIR/pmsignal.XXXXXXXXX"` || exit 1
trap "rm -rf $tmp; exit \$status" 0 1 2 3 15
prog=`basename $0`
sigs="HUP USR1 USR2 TERM KILL"

cat > $tmp/usage << EOF
# Usage: [options] PID ... | name ...

Options:
  -a,--all          send signal to all named processes (killall mode)
  -d,--debug        extra debugging output (especially target PID lists)
  -l,--list         list available signals
  -n,--dry-run      show commands that would be executed, but do not execute them
  -p,--program      extract process identifiers from $PCP_RUN_DIR programs
  -s=N,--signal=N   signal to send ($sigs)"
  --help
EOF

ps_wide=-ww

usage()
{
    [ ! -z "$@" ] && echo $@ 1>&2
    pmgetopt --progname=$prog --config=$tmp/usage --usage
    exit 1
}

check()
{
    for sig in $sigs
    do
	[ $sig = "$1" ] && echo $sig && return
    done
    usage "$prog: invalid signal - $1"
}

# sanitize COMMAND field in ps output ...
# - COMMAND is always $5 for awk in our ps usage here
# - no changes for heading and PCP processes (command starts with "pm")
# - strip non-flag values from others, so we don't leak potential
#   secrets into the world writable $auditfile
#
# trickier than it seems to preserve awk's whitespace
#
_sanitize_cmd_args()
{
    sed -e 's/$/ /' \
    | $PCP_AWK_PROG '
$1 == "PID"	{ print; next }
$5 ~ /^pm[a-z]*$/ || $5 ~ /[/]pm[a-z]*$/	{
	print; next
    }
$5 ~ /[/]?sh$/ && ($6 ~ /^pm[a-z]*$/ || $6 ~ /[/]pm[a-z]*$/)	{
	print; next
    }
$5 ~ /[/]?sh$/ && $6 == "-c" && ($7 ~ /^pm[a-z]*$/ || $7 ~ /[/]pm[a-z]*$/)	{
	print; next
    }
$5 ~ /[/]?sudo$/ && ($6 ~ /^pm[a-z]*$/ || $6 ~ /[/]pm[a-z]*$/)	{
	print; next
    }
    {
	# some commands have a "safe" first argument
	if ($5 ~ /[/]?sh$/ || $5 ~ /[/]?sudo$/ || $5 ~ /[/]?sshd-session:$/)
	    start = 7
	else
	    start = 6
	for (i = start; i <= NF; i++) {
	    line = $0
	    # match the first i-1 fields + trailing whitespace
	    pat = "^([ \t]*[^ \t]+[ \t]+){" i-1 "}"
	    if (match(line, pat)) {
		# spilt line preserving whitespace
		prefix = substr(line, 1, RLENGTH)
		rest = substr(line, RLENGTH + 1)
		if (rest !~ /^-/) {
		    # obfuscate if it does not start with a "-"
		    sub(/^[^ 	]*/,"...",rest)
		    $0 = prefix rest
		}
		else if (rest ~ /^--[^ 	]*=/) {
		    # obfuscate anything after --foo=
		    sub(/=[^ 	]*/,"=...",rest)
		    $0 = prefix rest
		}
		else if (match(rest, /^-[a-zA-Z0-9][a-zA-Z0-9]*[^a-zA-Z0-9 	]/)) {
		    # obfuscate anything after -<alphnum>...<not alphanum>
		    # e.g. -HX-API-Key:secret for curl(1) => -HX...
		    match(rest, /^-[a-zA-Z0-9][a-zA-Z0-9]*[^a-zA-Z0-9 	]/)
		    part_a = substr(rest, 1, RLENGTH)
		    part_b = substr(rest, RLENGTH + 1)
		    sub(/[^ 	]*/,"...",part_b)
		    $0 = prefix part_a part_b
		}
	    }
	}
	print
    }' \
    | sed -e 's/  *$//'
}

# ps header then one line for each pid in the args
#
_ps_multiple_pids()
{
    _hdr=true
    for _pid
    do
	$PCP_PS_PROG $ps_wide -o pid,ppid,user,group,command -p $_pid \
	| $PCP_AWK_PROG '
NR == 1 && "'"$_hdr"'" == "true"	{ print; next }
NR == 2					{ print }' \
	| _sanitize_cmd_args \
	| sed -e "s/^/[$$] /" >>$auditfile
	_hdr=false
    done
}

# optional auditing if $auditfile already exists and is writeable
#
auditfile=$PCP_TMP_DIR/pmsignal.log
if [ -f $auditfile ] && [ ! -L $auditfile ] && [ -w $auditfile ]
then
    echo "[$$] `date +%Y-%m-%d\ %H:%M:%S.%N` args: $*" >>$auditfile
    $PCP_PS_PROG $ps_wide -o pid,ppid,user,group,command -p $$ >$tmp/ps 2>&1
    sed -e "s/^/[$$] /" <$tmp/ps >>$auditfile
    # and roll your own pstree -s with extra process info
    #
    while true
    do
	ppid=`$PCP_AWK_PROG <$tmp/ps '$1 ~ /^[0-9][0-9]*$/ { print $2 }'`
	[ -z "$ppid" ] && break
	$PCP_PS_PROG $ps_wide -o pid,ppid,user,group,command -p $ppid >$tmp/ps 2>&1
	_sanitize_cmd_args <$tmp/ps \
	| sed -e '/^  *PID/d' -e "s/^/[$$] /" >>$auditfile
	[ "$ppid" = 1 ] && break
    done
fi

signal=TERM
pmsignal=""
aflag=false
debug=false
lflag=false
nflag=false
pflag=false

ARGS=`pmgetopt --progname=$prog --config=$tmp/usage -- "$@"`
[ $? != 0 ] && exit 1

eval set -- "$ARGS"
while [ $# -gt 0 ]
do
    case "$1"
    in
	-a)	aflag=true ;;
	-d)	debug=true ;;
	-l)	lflag=true ;;
	-n)	nflag=true ;;
	-p)	pflag=true ;;
	-s)	signal=`check "$2"`
		shift
		;;
	--)	shift
		break
		;;
	-\?)	usage ""
		;;
    esac
    shift
done

$lflag && echo "$sigs" && exit 0

[ $aflag = true -a $pflag = true ] && \
    usage "$prog: Cannot specify both \"all\" and \"program\" modes"
[ $# -lt 1 ] && usage "$prog: Insufficient arguments"


if $aflag
then
    pids=''
    pfx=''
    for name in "$@"; do
	program=`basename "$name"`
	pidlist=`_get_pids_by_name -a "$program" | tr '\012' ' '`
	$debug && echo "pidlist=$pidlist"
	if [ -n "$pidlist" ]
	then
	    # matched at least one process
	    pids="$pids$pfx$pidlist"
	    pfx=' '
	fi
    done
    if [ -f $auditfile ] && [ ! -L $auditfile ] && [ -w $auditfile ]
    then
	if [ -n "$pids" ]
	then
	    echo "[$$] -a $@ expands to target PIDs $pids ..." >>$auditfile
	    _ps_multiple_pids $pids
	else
	    echo "[$$] -a expands to nothing" >>$auditfile
	fi
    fi
elif $pflag
then
    pids=''
    pfx=''
    for name in "$@"; do
	program=`basename "$name"`
	pidlist=`cat "$PCP_RUN_DIR/${program}.pid" 2>/dev/null`
	$debug && echo "pidlist=$pidlist"
	if [ -n "$pidlist" ]
	then
	    # matched at least one process
	    pids="$pids$pfx$pidlist"
	    pfx=' '
	fi
    done
    if [ -f $auditfile ] && [ ! -L $auditfile ] && [ -w $auditfile ]
    then
	if [ -n "$pids" ]
	then
	    echo "[$$] -p $@ expands to target PIDs $pids ..." >>$auditfile
	    _ps_multiple_pids $pids
	else
	    echo "[$$] -p expands to nothing" >>$auditfile
	fi
    fi
else
    pids="$@"
    if [ -f $auditfile ] && [ ! -L $auditfile ] && [ -w $auditfile ]
    then
	if [ -n "$pids" ]
	then
	    echo "[$$] target PIDs $pids ..." >>$auditfile
	    _ps_multiple_pids $pids
	else
	    echo "[$$] no targets" >>$auditfile
	fi
    fi
fi
$nflag && pmsignal=echo

sts=0
# some versions of kill include a gratitous \n after and error
# message, hence the sed at the end
if [ "$PCP_PLATFORM" = mingw ]
then
    for pid in $pids ; do
	$pmsignal pcp-setevent $signal $pid
	if [ $? -ne 0 ]
	then
	    echo "pmsignal: failing command: $pmsignal pcp-setevent $signal $pid"
	    sts=1
	fi
    done
else
    for pid in $pids ; do
	$pmsignal kill -$signal $pid
	if [ $? -ne 0 ]
	then
	    echo "pmsignal: failing command: $pmsignal kill  $signal $pid"
	    sts=1
	fi
    done
fi 2>&1 \
| sed -e '/^$/d'

status=$sts
exit
